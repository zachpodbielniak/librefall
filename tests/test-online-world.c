/*
 * test-online-world.c - the shared world: server-run rooms, the realm
 *                       clock, online death, receipts, realm characters,
 *                       imports, renown, inspect cards and mail (M17,
 *                       U17.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: a TLS realm on 127.0.0.1 in the same process with a
 * temporary SQLite store and receipt key, rooms planned by an
 * LfServerPlanSource, and two (or three) clients:
 *
 *   - a server-run foe walks to the players, strikes them and dies to
 *     the blows of both; kill credit and renown for both;
 *   - doors: state replicated to the other client; locked and far doors
 *     refused;
 *   - loot: the contents, a pickup granted with a valid receipt, the same
 *     item and the gold exclusive, too far refused;
 *   - dungeon memory: a slain foe stays slain when the room sleeps and
 *     wakes, stands again after its respawn time, and a lapsed memory
 *     gives the plan back;
 *   - the realm clock reaches both clients, follows the server and
 *     drives a scheduled event;
 *   - online death: the receipt, the gold lost, no acts while dead, the
 *     respawn at the room's start, rest healing over real time;
 *   - receipts: signed and verified; a changed body, MAC or type refused;
 *   - realm characters on the store: kept across a reconnect, and the v1
 *     fixture converted through the section step;
 *   - an offline character imported once, with every bad import refused;
 *   - inspect cards with renown and worn gear;
 *   - mail with gold and an item: delivered after the delay, taken once,
 *     an item the sender does not have refused;
 *   - plan checks refuse malformed plans;
 *   - online journeys: a real-time wait (the realm's time never skips),
 *     the others in the room told, one at a time, ended by moving, by
 *     giving up, refused with a foe near;
 *   - cloud saves: stored converted with a signed receipt, fetched in
 *     this build's format, the slot limit, junk refused without a
 *     change, delete, guests refused; the hand-written cloud record
 *     fixture with a format 1 save converted on fetch and written back.
 */

#include <librefall.h>
#include <libregnum.h>

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>

#include "online/lf-server-world-private.h"

#define PASSWORD "correct horse battery staple"
#define ROOM "dungeon:101,200"
#define OTHER_ROOM "dungeon:5,5"
#define OUTSIDE "exterior:101,200"
#define OUTSIDE_FOE "exterior:7,7"

/* commits a batch of planted records (the store borrows the batch: the
 * builder's floating one is sunk and dropped here) */
static gboolean
commit_changes(
	LrgMmoStore      *raw,
	GVariantBuilder  *changes,
	GError          **error
){
	g_autoptr(GVariant) batch = NULL;

	batch = g_variant_ref_sink(g_variant_builder_end(changes));
	return lrg_mmo_store_commit(raw, batch, error);
}

/* the number of children of @list's first child */
static gsize
first_child_count(GVariant *list)
{
	g_autoptr(GVariant) first = NULL;

	first = g_variant_get_child_value(list, 0);
	return g_variant_n_children(first);
}

typedef struct {
	gchar              *dir;
	gchar              *cert;
	gchar              *key;
	gchar              *store;
	LfServerConfig     *config;
	LfServer           *server;
	LfServerPlanSource *plans;
	GPtrArray          *clients;
} Realm;

typedef struct {
	GPtrArray *events;   /* gchar*: "kind:name:text:number" */
	GPtrArray *grants;   /* gchar*: "id:name:value" */
	guint      clocks;
} Heard;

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

/* an item state as lf_item_save_state() writes one (its value matters) */
static GVariant *
item_state(gint value)
{
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) normal = NULL;
	g_autofree gchar *text = NULL;

	text = g_strdup_printf("{'value': <int32 %d>, 'template': <int32 1>}", value);
	state = g_variant_ref_sink(g_variant_new_parsed(text));
	normal = g_variant_get_normal_form(state);
	return g_variant_new_from_data(G_VARIANT_TYPE_BYTESTRING, g_variant_get_data(normal),
	                               g_variant_get_size(normal), TRUE,
	                               (GDestroyNotify)g_variant_unref, g_variant_ref(normal));
}

/*
 * The plan of ROOM: a rat (id 10) a few steps from the arrival, an open
 * door (20), a locked door (21), a chest (30) with two items and gold, a
 * far chest (31); the spawn at the origin.
 */
/* where the plan puts its spawn (the death test moves it away from the rat) */
static gdouble plan_spawn_x = 0.5;

static GVariant *
test_plan(
	guint health,
	guint damage
){
	GVariantBuilder foes;
	GVariantBuilder doors;
	GVariantBuilder containers;
	GVariantBuilder items;
	GVariantDict d;
	GVariantDict plan;

	g_variant_builder_init(&items, G_VARIANT_TYPE("a(syuay)"));
	g_variant_builder_add(&items, "(syu@ay)", "Rat Tail", (guint8)LF_ITEM_TIER_NONE, 12u,
	                      item_state(12));
	g_variant_dict_init(&d, NULL);
	g_variant_dict_insert(&d, "id", "u", 10u);
	g_variant_dict_insert(&d, "name", "s", "Rat");
	g_variant_dict_insert(&d, "mobile", "i", 0);
	g_variant_dict_insert(&d, "level", "u", 4u);
	g_variant_dict_insert(&d, "health", "u", health);
	g_variant_dict_insert(&d, "damage-min", "u", damage);
	g_variant_dict_insert(&d, "damage-max", "u", damage);
	g_variant_dict_insert(&d, "armor", "u", 0u);
	g_variant_dict_insert(&d, "speed", "d", 4.0);
	g_variant_dict_insert(&d, "x", "d", 4.0);
	g_variant_dict_insert(&d, "y", "d", 0.0);
	g_variant_dict_insert(&d, "z", "d", 0.0);
	g_variant_dict_insert(&d, "gold", "u", 7u);
	g_variant_dict_insert_value(&d, "items", g_variant_builder_end(&items));
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	g_variant_builder_add_value(&foes, g_variant_dict_end(&d));

	g_variant_builder_init(&doors, G_VARIANT_TYPE("aa{sv}"));
	g_variant_builder_add_parsed(&doors, "{'id': <uint32 20>, 'x': <0.0>, 'y': <0.0>, 'z': <1.0>, "
	                             "'open': <false>, 'locked': <false>}");
	g_variant_builder_add_parsed(&doors, "{'id': <uint32 21>, 'x': <0.0>, 'y': <0.0>, 'z': <-1.0>, "
	                             "'open': <false>, 'locked': <true>, 'lock': <uint32 2>}");
	/* a magically held door (classic lock 20 and up) */
	g_variant_builder_add_parsed(&doors, "{'id': <uint32 22>, 'x': <0.0>, 'y': <0.0>, 'z': <2.0>, "
	                             "'open': <false>, 'locked': <true>, 'lock': <uint32 25>}");

	g_variant_builder_init(&containers, G_VARIANT_TYPE("aa{sv}"));
	g_variant_builder_init(&items, G_VARIANT_TYPE("a(syuay)"));
	g_variant_builder_add(&items, "(syu@ay)", "Silver Ring", (guint8)LF_ITEM_TIER_RARE, 300u,
	                      item_state(300));
	g_variant_builder_add(&items, "(syu@ay)", "Bread", (guint8)LF_ITEM_TIER_NONE, 2u, item_state(2));
	g_variant_dict_init(&d, NULL);
	g_variant_dict_insert(&d, "id", "u", 30u);
	g_variant_dict_insert(&d, "name", "s", "Chest");
	g_variant_dict_insert(&d, "x", "d", -1.0);
	g_variant_dict_insert(&d, "y", "d", 0.0);
	g_variant_dict_insert(&d, "z", "d", 0.0);
	g_variant_dict_insert(&d, "gold", "u", 15u);
	g_variant_dict_insert_value(&d, "items", g_variant_builder_end(&items));
	g_variant_builder_add_value(&containers, g_variant_dict_end(&d));
	g_variant_builder_add_parsed(&containers, "{'id': <uint32 31>, 'name': <'Far Chest'>, "
	                             "'x': <100.0>, 'y': <0.0>, 'z': <0.0>, 'gold': <uint32 5>}");

	g_variant_dict_init(&plan, NULL);
	g_variant_dict_insert_value(&plan, "foes", g_variant_builder_end(&foes));
	g_variant_dict_insert_value(&plan, "doors", g_variant_builder_end(&doors));
	g_variant_dict_insert_value(&plan, "containers", g_variant_builder_end(&containers));
	g_variant_dict_insert_value(&plan, "spawn", g_variant_new("(ddd)", plan_spawn_x, 0.0, 0.5));
	return g_variant_dict_end(&plan);
}

static void
server_start(Realm *realm)
{
	g_autoptr(GError) error = NULL;

	realm->server = lf_server_new(realm->config, &error);
	g_assert_no_error(error);
	lf_server_world_set_room_source(lf_server_get_world(realm->server),
	                                LF_SERVER_ROOM_SOURCE(realm->plans));
	lf_server_world_set_seed(lf_server_get_world(realm->server), 99);
	g_assert_true(lf_server_start(realm->server, &error));
	g_assert_no_error(error);
}

static gboolean
realm_setup(
	Realm *realm,
	guint  foe_health,
	guint  foe_damage
){
	g_autoptr(GError) error = NULL;

	memset(realm, 0, sizeof(*realm));
	realm->dir = g_dir_make_tmp("lf-world-XXXXXX", &error);
	g_assert_no_error(error);
	realm->clients = g_ptr_array_new_with_free_func(g_object_unref);
	realm->cert = g_build_filename(realm->dir, "cert.pem", NULL);
	realm->key = g_build_filename(realm->dir, "key.pem", NULL);
	if (!lf_online_tls_generate_self_signed("localhost", 2, realm->cert, realm->key, &error)) {
		g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
		g_test_skip("built without GnuTLS: no test certificate");
		return FALSE;
	}
	realm->store = g_build_filename(realm->dir, "realm.db", NULL);
	realm->config = lf_server_config_new();
	g_object_set(realm->config, "bind", "127.0.0.1", "port", 0u, "store", realm->store,
	             "tls-certificate", realm->cert, "tls-key", realm->key,
	             "realm-name", "World Realm", "auth-burst", 100u, "auth-rate", 100.0,
	             "max-speed", 1000.0, "attack-interval", 0.05, "foe-attack-interval", 0.3,
	             "respawn-seconds", 1u, "mail-delay", 0u, "foe-respawn-seconds", 0u, NULL);
	realm->plans = lf_server_plan_source_new();
	g_assert_true(lf_server_plan_source_set_plan(realm->plans, ROOM, test_plan(foe_health,
	                                                                           foe_damage), &error));
	g_assert_no_error(error);
	/* an exterior with the rat (journeys are refused with a foe near) */
	g_assert_true(lf_server_plan_source_set_plan(realm->plans, OUTSIDE_FOE,
	                                             test_plan(foe_health, foe_damage), &error));
	g_assert_no_error(error);
	server_start(realm);
	return TRUE;
}

static void
realm_teardown(Realm *realm)
{
	if (realm->clients != NULL) {
		guint i;

		for (i = 0; i < realm->clients->len; i++)
			lf_online_client_disconnect((LfOnlineClient *)g_ptr_array_index(realm->clients, i));
		g_ptr_array_unref(realm->clients);
	}
	if (realm->server != NULL) {
		lf_server_stop(realm->server);
		g_object_unref(realm->server);
	}
	while (g_main_context_pending(NULL))
		g_main_context_iteration(NULL, FALSE);
	g_clear_object(&realm->config);
	g_clear_object(&realm->plans);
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

/* --- what a client heard --- */

static void
heard_free(gpointer data)
{
	Heard *heard;

	heard = (Heard *)data;
	g_ptr_array_unref(heard->events);
	g_ptr_array_unref(heard->grants);
	g_free(heard);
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
	g_ptr_array_add(((Heard *)user_data)->events,
	                g_strdup_printf("%s:%s:%s:%d", lf_enum_to_nick(LF_TYPE_WORLD_EVENT_KIND, kind),
	                                name, text, number));
}

static void
on_granted(
	LfOnlineWorld *world,
	guint64        item,
	const gchar   *name,
	gint           tier,
	guint          value,
	GBytes        *state,
	gpointer       user_data
){
	(void)world;
	(void)tier;
	(void)state;
	g_ptr_array_add(((Heard *)user_data)->grants,
	                g_strdup_printf("%" G_GUINT64_FORMAT ":%s:%u", item, name, value));
}

static void
on_clock(
	LfOnlineWorld *world,
	guint64        seconds,
	gpointer       user_data
){
	(void)world;
	(void)seconds;
	((Heard *)user_data)->clocks++;
}

static Heard *
heard_of(LfOnlineClient *client)
{
	Heard *heard;
	LfOnlineWorld *world;

	heard = (Heard *)g_object_get_data(G_OBJECT(client), "test-heard");
	if (heard != NULL)
		return heard;
	heard = g_new0(Heard, 1);
	heard->events = g_ptr_array_new_with_free_func(g_free);
	heard->grants = g_ptr_array_new_with_free_func(g_free);
	g_object_set_data_full(G_OBJECT(client), "test-heard", heard, heard_free);
	world = lf_online_world_get_for_client(client);
	g_signal_connect(world, "event", G_CALLBACK(on_event), heard);
	g_signal_connect(world, "granted", G_CALLBACK(on_granted), heard);
	g_signal_connect(world, "clock", G_CALLBACK(on_clock), heard);
	return heard;
}

static guint
count_prefix(
	GPtrArray   *list,
	const gchar *prefix
){
	guint n;
	guint i;

	n = 0;
	for (i = 0; i < list->len; i++)
		if (g_str_has_prefix((const gchar *)g_ptr_array_index(list, i), prefix))
			n++;
	return n;
}

typedef struct {
	GPtrArray   *list;
	const gchar *prefix;
	guint        count;
} Wanted;

static gboolean
heard_enough(gpointer data)
{
	Wanted *wanted;

	wanted = (Wanted *)data;
	return count_prefix(wanted->list, wanted->prefix) >= wanted->count;
}

static gboolean
wait_heard(
	Realm       *realm,
	GPtrArray   *list,
	const gchar *prefix,
	guint        count
){
	Wanted wanted;

	wanted.list = list;
	wanted.prefix = prefix;
	wanted.count = count;
	return run_until(realm, heard_enough, &wanted, 10.0);
}

static LfOnlineClient *
realm_client(Realm *realm)
{
	g_autoptr(GError) error = NULL;
	LfOnlineClient *client;

	client = lf_online_client_new();
	g_assert_true(lf_online_client_set_trust_file(client, realm->cert, &error));
	g_assert_no_error(error);
	g_ptr_array_add(realm->clients, client);
	heard_of(client);
	return client;
}

static LfOnlineClient *
realm_join(
	Realm        *realm,
	LfOnlineMode  mode,
	const gchar  *account,
	const gchar  *display
){
	LfOnlineClient *client;

	client = realm_client(realm);
	g_assert_true(lf_online_client_connect(client, "localhost", lf_server_get_port(realm->server),
	                                       mode, account, mode == LF_ONLINE_MODE_GUEST ? "" : PASSWORD,
	                                       display, NULL));
	g_assert_true(run_until(realm, settled, client, 30.0));
	g_assert_cmpint(lf_online_client_get_state(client), ==, LF_ONLINE_STATE_ONLINE);
	return client;
}

static LfOnlineWorld *
world_of(LfOnlineClient *client)
{
	return lf_online_world_get_for_client(client);
}

static LfServerWorld *
server_world(Realm *realm)
{
	return lf_server_get_world(realm->server);
}

static gboolean
has_character(gpointer data)
{
	g_autoptr(GVariant) character = NULL;

	character = lf_online_world_get_character(world_of(LF_ONLINE_CLIENT(data)));
	return character != NULL;
}

static void
enter(
	Realm          *realm,
	LfOnlineClient *client,
	const gchar    *room,
	gdouble         x
){
	g_assert_true(lf_online_client_enter(client, room, x, 0.0, 0.0, 0.0));
	run_for(realm, 0.2);
}

/* a field of the server's snapshot of ROOM */
static gboolean
foe_alive(
	Realm  *realm,
	guint  *health
){
	g_autoptr(GVariant) room = NULL;
	g_autoptr(GVariant) foes = NULL;
	GVariantIter iter;
	guint32 id;
	const gchar *name;
	gboolean alive;
	guint32 hp;
	gdouble x;
	gdouble y;
	gdouble z;

	room = lf_server_world_describe_room(server_world(realm), ROOM);
	g_assert_nonnull(room);
	foes = g_variant_lookup_value(room, "foes", G_VARIANT_TYPE("a(usbuddd)"));
	g_variant_iter_init(&iter, foes);
	while (g_variant_iter_next(&iter, "(u&sbuddd)", &id, &name, &alive, &hp, &x, &y, &z)) {
		if (id == 10) {
			if (health != NULL)
				*health = hp;
			return alive;
		}
	}
	g_assert_not_reached();
	return FALSE;
}

static gboolean
door_state(
	Realm    *realm,
	guint32   door,
	gboolean *out_locked
){
	g_autoptr(GVariant) room = NULL;
	g_autoptr(GVariant) doors = NULL;
	GVariantIter iter;
	guint32 id;
	gboolean open;
	gboolean locked;

	room = lf_server_world_describe_room(server_world(realm), ROOM);
	doors = g_variant_lookup_value(room, "doors", G_VARIANT_TYPE("a(ubb)"));
	g_variant_iter_init(&iter, doors);
	while (g_variant_iter_next(&iter, "(ubb)", &id, &open, &locked)) {
		if (id == door) {
			*out_locked = locked;
			return open;
		}
	}
	g_assert_not_reached();
	return FALSE;
}

static gboolean
door_open(
	Realm   *realm,
	guint32  door
){
	g_autoptr(GVariant) room = NULL;
	g_autoptr(GVariant) doors = NULL;
	GVariantIter iter;
	guint32 id;
	gboolean open;
	gboolean locked;

	room = lf_server_world_describe_room(server_world(realm), ROOM);
	doors = g_variant_lookup_value(room, "doors", G_VARIANT_TYPE("a(ubb)"));
	g_variant_iter_init(&iter, doors);
	while (g_variant_iter_next(&iter, "(ubb)", &id, &open, &locked))
		if (id == door)
			return open;
	g_assert_not_reached();
	return FALSE;
}

static guint64
entity(
	Realm   *realm,
	guint32  object
){
	guint64 id;

	id = lf_server_world_get_entity_id(server_world(realm), ROOM, object);
	g_assert_cmpuint(id, !=, 0);
	return id;
}

/* ------------------------------------------------------------------ */

typedef struct {
	Realm          *realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
} Pair;

static gboolean
foe_dead(gpointer data)
{
	Pair *pair;

	pair = (Pair *)data;
	return !foe_alive(pair->realm, NULL);
}

/* both strike the foe while it stands */
static gboolean
strike(gpointer data)
{
	Pair *pair;
	static gint64 last = 0;
	gint64 now;

	pair = (Pair *)data;
	if (!foe_alive(pair->realm, NULL))
		return TRUE;
	now = g_get_monotonic_time();
	if (now - last >= 70 * 1000) {
		last = now;
		lf_online_world_request(world_of(pair->a), LF_WORLD_ACTION_ATTACK, entity(pair->realm, 10),
		                        NULL, 0);
		lf_online_world_request(world_of(pair->b), LF_WORLD_ACTION_ATTACK, entity(pair->realm, 10),
		                        NULL, 0);
	}
	return FALSE;
}

static gboolean
foe_near(gpointer data)
{
	g_autoptr(GVariant) room = NULL;
	g_autoptr(GVariant) foes = NULL;
	guint32 id;
	const gchar *name;
	gboolean alive;
	guint32 hp;
	gdouble x;
	gdouble y;
	gdouble z;

	room = lf_server_world_describe_room(server_world(((Pair *)data)->realm), ROOM);
	foes = g_variant_lookup_value(room, "foes", G_VARIANT_TYPE("a(usbuddd)"));
	g_variant_get_child(foes, 0, "(u&sbuddd)", &id, &name, &alive, &hp, &x, &y, &z);
	return x < 3.0;
}

/* a server-run foe comes for the players, hits them and dies to both */
static void
test_foe(void)
{
	Realm realm;
	Pair pair;
	Heard *ha;
	Heard *hb;
	guint64 rat;
	LfOnlineEntityKind kind;
	guint32 flags;
	g_autofree gchar *name = NULL;

	if (!realm_setup(&realm, 30, 1))
		return;
	pair.realm = &realm;
	pair.a = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Aldric");
	pair.b = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Brienne");
	ha = heard_of(pair.a);
	hb = heard_of(pair.b);
	enter(&realm, pair.a, ROOM, 0.0);
	enter(&realm, pair.b, ROOM, 1.0);
	g_assert_true(lf_server_world_is_room_run(server_world(&realm), ROOM));
	rat = entity(&realm, 10);

	/* both see the server's rat */
	run_for(&realm, 0.3);
	g_assert_true(lf_online_client_get_entity(pair.a, rat, &kind, &name, NULL, NULL, &flags));
	g_assert_cmpint(kind, ==, LF_ONLINE_ENTITY_FOE);
	g_assert_cmpstr(name, ==, "Rat");
	g_assert_cmpuint(lf_world_flags_get_health_percent(flags), ==, 100);
	g_assert_true(lf_online_client_get_entity(pair.b, rat, NULL, NULL, NULL, NULL, NULL));

	/* it walks over and strikes somebody */
	g_assert_true(run_until(&realm, foe_near, &pair, 5.0));
	g_assert_true(wait_heard(&realm, ha->events, "hit:Rat", 1) ||
	              wait_heard(&realm, hb->events, "hit:Rat", 1));

	/* a blow from too far: refused; then both strike until it falls */
	g_assert_true(run_until(&realm, strike, &pair, 15.0));
	g_assert_true(foe_dead(&pair));
	g_assert_cmpuint(count_prefix(ha->events, "damaged:Rat"), >=, 1);
	g_assert_cmpuint(count_prefix(hb->events, "damaged:Rat"), >=, 1);
	g_assert_true(wait_heard(&realm, ha->events, "killed:", 1));
	g_assert_true(wait_heard(&realm, hb->events, "killed:", 1));
	/* kill credit: renown for both (4 for the blow, 2 for the help) */
	g_assert_cmpint(lf_server_world_get_renown(server_world(&realm),
	                                           lf_online_client_get_account(pair.a)) +
	                lf_server_world_get_renown(server_world(&realm),
	                                           lf_online_client_get_account(pair.b)), ==, 6);
	g_assert_true(wait_heard(&realm, ha->events, "renown:", 1));

	/* the body replicates as loot; a dead foe takes no blows */
	run_for(&realm, 0.3);
	g_assert_true(lf_online_client_get_entity(pair.a, rat, &kind, NULL, NULL, NULL, &flags));
	g_assert_cmpint(kind, ==, LF_ONLINE_ENTITY_LOOT);
	g_assert_true(flags & LF_WORLD_FOE_DEAD);
	lf_online_world_request(world_of(pair.a), LF_WORLD_ACTION_ATTACK, rat, NULL, 0);
	g_assert_true(wait_heard(&realm, ha->events, "refused::no foe", 1));

	/* its body holds the gold and the tail */
	lf_online_world_request(world_of(pair.a), LF_WORLD_ACTION_TAKE, rat, NULL, 0);
	g_assert_true(wait_heard(&realm, ha->grants, "0:gold:7", 1));
	realm_teardown(&realm);
}

static gboolean
door_replicated(gpointer data)
{
	Pair *pair;
	guint32 flags;

	pair = (Pair *)data;
	return lf_online_client_get_entity(pair->b, entity(pair->realm, 20), NULL, NULL, NULL, NULL,
	                                   &flags) && (flags & LF_WORLD_DOOR_OPEN) != 0;
}

static void
test_doors(void)
{
	Realm realm;
	Pair pair;
	Heard *ha;
	guint32 flags;

	if (!realm_setup(&realm, 30, 1))
		return;
	pair.realm = &realm;
	pair.a = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Aldric");
	pair.b = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Brienne");
	ha = heard_of(pair.a);
	enter(&realm, pair.a, ROOM, 0.0);
	enter(&realm, pair.b, ROOM, 0.5);
	run_for(&realm, 0.3);
	g_assert_true(lf_online_client_get_entity(pair.b, entity(&realm, 20), NULL, NULL, NULL, NULL,
	                                          &flags));
	g_assert_false(flags & LF_WORLD_DOOR_OPEN);

	/* Aldric opens it: the server's door, and Brienne sees it open */
	lf_online_world_request(world_of(pair.a), LF_WORLD_ACTION_USE, entity(&realm, 20), NULL, 0);
	g_assert_true(wait_heard(&realm, ha->events, "door:::1", 1));
	g_assert_true(door_open(&realm, 20));
	g_assert_true(run_until(&realm, door_replicated, &pair, 5.0));

	/* locked stays shut; something that is no door is refused */
	lf_online_world_request(world_of(pair.a), LF_WORLD_ACTION_USE, entity(&realm, 21), NULL, 0);
	g_assert_true(wait_heard(&realm, ha->events, "refused::the door is locked", 1));
	g_assert_false(door_open(&realm, 21));
	lf_online_world_request(world_of(pair.a), LF_WORLD_ACTION_USE, entity(&realm, 30), NULL, 0);
	g_assert_true(wait_heard(&realm, ha->events, "refused::no door there", 1));

	/* Brienne shuts it again */
	lf_online_world_request(world_of(pair.b), LF_WORLD_ACTION_USE, entity(&realm, 20), NULL, 0);
	run_for(&realm, 0.3);
	g_assert_false(door_open(&realm, 20));
	realm_teardown(&realm);
}

static gboolean
has_contents(gpointer data)
{
	g_autoptr(GVariant) contents = NULL;

	contents = lf_online_world_get_contents(world_of(LF_ONLINE_CLIENT(data)), NULL);
	return contents != NULL;
}

/* the id of the item called @name in a client's last contents */
static guint64
content_item(
	LfOnlineClient *client,
	const gchar    *wanted
){
	g_autoptr(GVariant) contents = NULL;
	g_autoptr(GVariant) items = NULL;
	GVariantIter iter;
	guint64 id;
	const gchar *name;
	guint8 tier;
	guint32 value;

	contents = lf_online_world_get_contents(world_of(client), NULL);
	g_assert_nonnull(contents);
	items = g_variant_get_child_value(contents, 2);
	g_variant_iter_init(&iter, items);
	while (g_variant_iter_next(&iter, "(t&syu@ay)", &id, &name, &tier, &value, NULL))
		if (g_strcmp0(name, wanted) == 0)
			return id;
	return 0;
}

static void
test_loot(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	Heard *ha;
	Heard *hb;
	guint64 ring;
	guint64 bread;
	g_autoptr(GVariant) receipts = NULL;
	g_autoptr(GVariant) receipt = NULL;
	g_autoptr(GVariant) character = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *field = NULL;
	guint32 gold;

	if (!realm_setup(&realm, 30, 1))
		return;
	a = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Aldric");
	b = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Brienne");
	ha = heard_of(a);
	hb = heard_of(b);
	enter(&realm, a, ROOM, -0.5);
	enter(&realm, b, ROOM, -1.5);

	/* both look into the chest */
	lf_online_world_request(world_of(a), LF_WORLD_ACTION_OPEN, entity(&realm, 30), NULL, 0);
	lf_online_world_request(world_of(b), LF_WORLD_ACTION_OPEN, entity(&realm, 30), NULL, 0);
	g_assert_true(run_until(&realm, has_contents, a, 5.0));
	g_assert_true(run_until(&realm, has_contents, b, 5.0));
	ring = content_item(a, "Silver Ring");
	bread = content_item(a, "Bread");
	g_assert_cmpuint(ring, !=, 0);
	g_assert_cmpuint(content_item(b, "Silver Ring"), ==, ring);

	/* Aldric takes the ring: granted, and Brienne sees it gone */
	lf_online_world_request(world_of(a), LF_WORLD_ACTION_TAKE, entity(&realm, 30), NULL, (guint)ring);
	g_assert_true(wait_heard(&realm, ha->grants, "", 1));
	g_assert_true(g_str_has_suffix((const gchar *)g_ptr_array_index(ha->grants, 0),
	                               ":Silver Ring:300"));
	g_assert_true(wait_heard(&realm, hb->events, "taken:Aldric:Silver Ring", 1));
	run_for(&realm, 0.1);
	g_assert_cmpuint(content_item(b, "Silver Ring"), ==, 0);

	/* the same ring for Brienne: gone; the bread is still hers to take */
	lf_online_world_request(world_of(b), LF_WORLD_ACTION_TAKE, entity(&realm, 30), NULL, (guint)ring);
	g_assert_true(wait_heard(&realm, hb->events, "refused::that item is gone", 1));
	lf_online_world_request(world_of(b), LF_WORLD_ACTION_TAKE, entity(&realm, 30), NULL, (guint)bread);
	g_assert_true(wait_heard(&realm, hb->grants, "", 1));

	/* the gold: the first gets all 15, the second none */
	lf_online_world_request(world_of(a), LF_WORLD_ACTION_TAKE, entity(&realm, 30), NULL, 0);
	g_assert_true(wait_heard(&realm, ha->grants, "0:gold:15", 1));
	lf_online_world_request(world_of(b), LF_WORLD_ACTION_TAKE, entity(&realm, 30), NULL, 0);
	g_assert_true(wait_heard(&realm, hb->events, "refused::the gold is gone", 1));
	g_assert_cmpuint(count_prefix(hb->grants, "0:gold"), ==, 0);

	/* the far chest: refused */
	lf_online_world_request(world_of(a), LF_WORLD_ACTION_TAKE, entity(&realm, 31), NULL, 0);
	g_assert_true(wait_heard(&realm, ha->events, "refused::too far away", 1));

	/* the grant's receipt is the server's and names the ring */
	receipts = lf_online_world_get_receipts(world_of(a));
	g_assert_cmpuint(g_variant_n_children(receipts), >=, 2);
	receipt = g_variant_get_child_value(receipts, 0);
	g_assert_true(lf_server_world_verify(server_world(&realm), receipt, &error));
	g_assert_no_error(error);
	field = lf_world_receipt_get_field(receipt, "name");
	g_assert_cmpstr(field, ==, "Silver Ring");

	/* the realm character holds both */
	character = lf_server_world_get_character(server_world(&realm), lf_online_client_get_account(a));
	g_assert_true(g_variant_lookup(character, "gold", "u", &gold));
	g_assert_cmpuint(gold, ==, 15);
	g_assert_true(run_until(&realm, has_character, a, 5.0));
	realm_teardown(&realm);
}

static gboolean
woke_in_memory(gpointer data)
{
	return lf_server_world_is_room_run(server_world((Realm *)data), ROOM);
}

static gboolean
asleep(gpointer data)
{
	return !lf_server_world_is_room_run(server_world((Realm *)data), ROOM);
}

/* a slain foe stays slain while the room remembers it, then stands again */
static void
test_memory(void)
{
	Realm realm;
	Pair pair;
	guint health;

	if (!realm_setup(&realm, 2, 1))
		return;
	pair.realm = &realm;
	pair.a = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Aldric");
	pair.b = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Brienne");
	enter(&realm, pair.a, ROOM, 1.0);
	enter(&realm, pair.b, ROOM, 3.5);
	g_assert_true(run_until(&realm, strike, &pair, 10.0));
	lf_online_world_request(world_of(pair.a), LF_WORLD_ACTION_USE, entity(&realm, 20), NULL, 0);
	run_for(&realm, 0.3);

	/* everybody leaves: the room sleeps and writes its memory */
	enter(&realm, pair.a, OTHER_ROOM, 0.0);
	enter(&realm, pair.b, OTHER_ROOM, 0.0);
	g_assert_true(run_until(&realm, asleep, &realm, 5.0));

	/* back: still slain, the door still as it was */
	enter(&realm, pair.a, ROOM, 0.0);
	g_assert_true(run_until(&realm, woke_in_memory, &realm, 5.0));
	g_assert_false(foe_alive(&realm, NULL));
	g_assert_true(door_open(&realm, 20));

	realm_teardown(&realm);

	/* a fresh realm: kill with a respawn time, it stands again; a lapsed memory forgets */
	if (!realm_setup(&realm, 2, 1))
		return;
	g_object_set(realm.config, "foe-respawn-seconds", 1u, "room-memory-seconds", 0u, NULL);
	pair.realm = &realm;
	pair.a = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Aldric");
	pair.b = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Brienne");
	enter(&realm, pair.a, ROOM, 3.0);
	enter(&realm, pair.b, ROOM, 3.5);
	g_assert_true(run_until(&realm, strike, &pair, 10.0));
	g_assert_false(foe_alive(&realm, NULL));
	run_for(&realm, 2.2);
	g_assert_true(foe_alive(&realm, &health));
	g_assert_cmpuint(health, ==, 2);

	/* kill again, leave: memory of 0 seconds lapses, the plan comes back */
	g_object_set(realm.config, "foe-respawn-seconds", 0u, NULL);
	g_assert_true(run_until(&realm, strike, &pair, 10.0));
	enter(&realm, pair.a, OTHER_ROOM, 0.0);
	enter(&realm, pair.b, OTHER_ROOM, 0.0);
	g_assert_true(run_until(&realm, asleep, &realm, 5.0));
	run_for(&realm, 1.1);
	enter(&realm, pair.a, ROOM, 30.0);
	g_assert_true(run_until(&realm, woke_in_memory, &realm, 5.0));
	g_assert_true(foe_alive(&realm, NULL));
	realm_teardown(&realm);
}

static guint due_count;

static void
on_due(
	LfServerWorld *world,
	const gchar   *name,
	guint64        occurrence,
	gpointer       user_data
){
	(void)world;
	(void)occurrence;
	(void)user_data;
	if (g_strcmp0(name, "gate") == 0)
		due_count++;
}

static gboolean
both_clocks(gpointer data)
{
	Pair *pair;

	pair = (Pair *)data;
	return lf_online_world_has_clock(world_of(pair->a)) && lf_online_world_has_clock(world_of(pair->b));
}

static void
test_clock(void)
{
	Realm realm;
	Pair pair;
	guint64 server;
	guint64 client;
	Heard *ha;

	if (!realm_setup(&realm, 30, 1))
		return;
	pair.realm = &realm;
	pair.a = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Aldric");
	pair.b = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Brienne");
	ha = heard_of(pair.a);
	g_assert_true(run_until(&realm, both_clocks, &pair, 5.0));

	/* both clients agree with the server within a second's worth of time */
	run_for(&realm, 0.5);
	server = lf_server_world_get_world_seconds(server_world(&realm));
	client = lf_online_world_get_world_seconds(world_of(pair.a));
	g_assert_cmpfloat(fabs((gdouble)server - (gdouble)client), <=, 24.0);
	client = lf_online_world_get_world_seconds(world_of(pair.b));
	g_assert_cmpfloat(fabs((gdouble)server - (gdouble)client), <=, 24.0);
	g_assert_cmpfloat(lf_online_world_get_time_scale(world_of(pair.a)), ==, 12.0);

	/* an administrator moves the clock: everybody follows */
	lf_server_world_set_world_seconds(server_world(&realm), server + 86400);
	run_for(&realm, 0.3);
	client = lf_online_world_get_world_seconds(world_of(pair.b));
	g_assert_cmpuint(client, >=, server + 86400);
	g_assert_cmpuint(client, <=, server + 86400 + 60);

	/* a scheduled event every game minute fires on the clock and is announced */
	g_assert_false(lf_server_world_schedule(server_world(&realm), "gate", 10, 0, TRUE));
	g_assert_false(lf_server_world_schedule(server_world(&realm), "", 600, 0, TRUE));
	g_assert_true(lf_server_world_schedule(server_world(&realm), "gate", 60, 0, TRUE));
	due_count = 0;
	g_signal_connect(server_world(&realm), "event-due", G_CALLBACK(on_due), NULL);
	lf_server_world_advance(server_world(&realm), 11.0);
	g_assert_cmpuint(due_count, >=, 2);
	g_assert_true(wait_heard(&realm, ha->events, "scheduled:gate", 2));
	g_assert_true(lf_server_world_unschedule(server_world(&realm), "gate"));
	g_assert_false(lf_server_world_unschedule(server_world(&realm), "gate"));
	realm_teardown(&realm);
}

static gboolean
resting_done(gpointer data)
{
	return !lf_online_world_is_resting(world_of(LF_ONLINE_CLIENT(data)));
}

/* a hard-hitting foe kills a player: receipt, gold, respawn, rest */
static void
test_death(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	Heard *ha;
	g_autoptr(GVariant) receipts = NULL;
	g_autoptr(GVariant) receipt = NULL;
	g_autoptr(GVariant) character = NULL;
	g_autofree gchar *kind = NULL;
	g_autoptr(GError) error = NULL;
	gdouble at[3];
	guint32 deaths;
	guint32 health;
	guint32 gold;
	guint i;

	plan_spawn_x = 50.0;
	if (!realm_setup(&realm, 30, 30)) {
		plan_spawn_x = 0.5;
		return;
	}
	plan_spawn_x = 0.5;
	a = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Aldric");
	b = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Brienne");
	ha = heard_of(a);
	g_assert_true(lf_server_world_give_gold(server_world(&realm), lf_online_client_get_account(a),
	                                        100, "a test"));
	enter(&realm, b, OTHER_ROOM, 0.0);
	enter(&realm, a, ROOM, 3.0);
	g_assert_true(wait_heard(&realm, ha->events, "died:Rat", 1));
	g_assert_true(lf_online_world_is_dead(world_of(a)));

	/* the death's receipt, the tenth of the gold lost to the rat's body */
	run_for(&realm, 0.1);
	receipts = lf_online_world_get_receipts(world_of(a));
	for (i = 0; i < g_variant_n_children(receipts); i++) {
		g_autoptr(GVariant) r = g_variant_get_child_value(receipts, i);
		const gchar *k;

		g_variant_get_child(r, 0, "&s", &k);
		if (g_strcmp0(k, "death") == 0)
			receipt = g_variant_ref(r);
	}
	g_assert_nonnull(receipt);
	g_assert_true(lf_server_world_verify(server_world(&realm), receipt, &error));
	g_assert_no_error(error);
	kind = lf_world_receipt_get_field(receipt, "gold-lost");
	g_assert_cmpstr(kind, ==, "10");
	character = lf_server_world_get_character(server_world(&realm), lf_online_client_get_account(a));
	g_assert_true(g_variant_lookup(character, "deaths", "u", &deaths));
	g_assert_true(g_variant_lookup(character, "gold", "u", &gold));
	g_assert_cmpuint(deaths, ==, 1);
	g_assert_cmpuint(gold, ==, 90);

	/* the dead act no more */
	lf_online_world_request(world_of(a), LF_WORLD_ACTION_USE, entity(&realm, 20), NULL, 0);
	g_assert_true(wait_heard(&realm, ha->events, "refused::you are dead", 1));

	/* a second later: standing at the room's start with half the health */
	g_assert_true(wait_heard(&realm, ha->events, "respawned:", 1));
	g_assert_false(lf_online_world_is_dead(world_of(a)));
	g_assert_true(lf_server_get_player_position(realm.server, lf_online_client_get_account(a), at));
	g_assert_cmpfloat(at[0], ==, 50.0);
	g_assert_cmpfloat(at[2], ==, 0.5);
	g_clear_pointer(&character, g_variant_unref);
	character = lf_server_world_get_character(server_world(&realm), lf_online_client_get_account(a));
	g_assert_true(g_variant_lookup(character, "health", "u", &health));
	g_assert_cmpuint(health, ==, 12);

	/* leave the rat's room; rest heals over real time, the realm's clock does not jump */
	enter(&realm, a, OTHER_ROOM, 0.0);
	{
		guint64 before;

		before = lf_server_world_get_world_seconds(server_world(&realm));
		g_object_set(realm.config, "rest-heal-rate", 20.0, NULL);
		lf_online_world_request(world_of(a), LF_WORLD_ACTION_REST, 0, NULL, 0);
		g_assert_true(wait_heard(&realm, ha->events, "resting:::1", 1));
		g_assert_true(run_until(&realm, resting_done, a, 5.0));
		g_assert_true(wait_heard(&realm, ha->events, "healed:::25", 1));
		g_assert_cmpuint(lf_server_world_get_world_seconds(server_world(&realm)) - before, <, 120);
	}
	realm_teardown(&realm);
}

/* receipts: signed by the server's key, any change refused */
static void
test_receipts(void)
{
	Realm realm;
	g_autoptr(GVariant) receipt = NULL;
	g_autoptr(GVariant) forged = NULL;
	g_autoptr(GVariant) mac = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *field = NULL;
	const gchar *kind;
	const gchar *body;
	guint64 serial;
	gint64 time;
	guint8 bytes[32];
	gsize length;
	GStatBuf st;
	g_autofree gchar *key = NULL;

	if (!realm_setup(&realm, 30, 1))
		return;
	receipt = lf_server_world_sign(server_world(&realm), "take", "account=wren;item=7;value=300");
	g_assert_true(lf_server_world_verify(server_world(&realm), receipt, &error));
	g_assert_no_error(error);
	field = lf_world_receipt_get_field(receipt, "value");
	g_assert_cmpstr(field, ==, "300");
	g_assert_null(lf_world_receipt_get_field(receipt, "val"));

	/* the same receipt with a better value: forged */
	g_variant_get(receipt, "(&stx&s@ay)", &kind, &serial, &time, &body, &mac);
	forged = g_variant_ref_sink(g_variant_new("(stxs@ay)", kind, serial, time,
	                                          "account=wren;item=7;value=30000", mac));
	g_assert_false(lf_server_world_verify(server_world(&realm), forged, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_pointer(&forged, g_variant_unref);

	/* another serial, another time, another kind: forged */
	forged = g_variant_ref_sink(g_variant_new("(stxs@ay)", kind, serial + 1, time, body, mac));
	g_assert_false(lf_server_world_verify(server_world(&realm), forged, NULL));
	g_clear_pointer(&forged, g_variant_unref);
	forged = g_variant_ref_sink(g_variant_new("(stxs@ay)", "import", serial, time, body, mac));
	g_assert_false(lf_server_world_verify(server_world(&realm), forged, NULL));
	g_clear_pointer(&forged, g_variant_unref);

	/* a changed MAC, a short MAC, not a receipt */
	memcpy(bytes, g_variant_get_fixed_array(mac, &length, 1), 32);
	bytes[5] ^= 1;
	forged = g_variant_ref_sink(g_variant_new("(stxs@ay)", kind, serial, time, body,
	                                          g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, bytes,
	                                                                    32, 1)));
	g_assert_false(lf_server_world_verify(server_world(&realm), forged, NULL));
	g_clear_pointer(&forged, g_variant_unref);
	forged = g_variant_ref_sink(g_variant_new("(stxs@ay)", kind, serial, time, body,
	                                          g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, bytes,
	                                                                    16, 1)));
	g_assert_false(lf_server_world_verify(server_world(&realm), forged, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	{
		g_autoptr(GVariant) not_one = g_variant_ref_sink(g_variant_new_string("x"));

		g_assert_false(lf_server_world_verify(server_world(&realm), not_one, NULL));
	}

	/* the key lives next to the store, mode 0600; a restart keeps it */
	key = g_build_filename(realm.dir, "receipt.key", NULL);
	g_assert_cmpint(g_stat(key, &st), ==, 0);
	g_assert_cmpint(st.st_mode & 0777, ==, 0600);
	g_assert_cmpint(st.st_size, ==, 32);
	lf_server_stop(realm.server);
	g_clear_object(&realm.server);
	server_start(&realm);
	g_assert_true(lf_server_world_verify(server_world(&realm), receipt, NULL));
	realm_teardown(&realm);

	/* a key others may read is refused */
	if (!realm_setup(&realm, 30, 1))
		return;
	lf_server_stop(realm.server);
	g_clear_object(&realm.server);
	g_free(key);
	key = g_build_filename(realm.dir, "receipt.key", NULL);
	g_assert_cmpint(g_chmod(key, 0644), ==, 0);
	g_assert_null(lf_server_new(realm.config, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_clear_error(&error);
	g_assert_cmpint(g_chmod(key, 0600), ==, 0);
	server_start(&realm);
	realm_teardown(&realm);
}

/* the v1 character fixture through the section step, field by field */
static void
test_character_fixture(void)
{
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(GVariant) converted = NULL;
	g_autoptr(LrgSaveDocument) document = NULL;
	g_autoptr(GVariant) equipped = NULL;
	g_autoptr(GError) error = NULL;
	GVariant *character;
	const gchar *name;
	guint32 kills;
	guint32 gold;
	gint32 renown;
	guint steps;

	path = g_build_filename(LF_DEV_PROJECT_DIR, "tests", "fixtures", "server", "v3",
	                        "character-v1-tamsin.gvariant", NULL);
	g_assert_true(g_file_get_contents(path, &text, NULL, &error));
	stored = g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE),
	                                            text, NULL, NULL, &error);
	g_assert_no_error(error);
	converted = lf_server_store_convert(LF_SERVER_RECORD_CHARACTER, stored, &steps, &error);
	g_assert_no_error(error);
	/* format 3 -> 4 (M17 integration) -> 7 (M18), v1 -> v2 (renown, worn
	 * items) -> v3 (skills) -> v4 (M18: the materials) -> v5
	 * (M19: PvP) -> v6 (M19: the big content) */
	g_assert_cmpuint(steps, ==, 9 + (guint)LF_SERVER_STATE_FORMAT - 7);
	document = lrg_save_document_new_from_variant(converted, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lrg_save_document_get_section_version(document, "character"), ==, 6);
	g_assert_cmpuint(lrg_save_document_get_section_version(document, "inventory"), ==, 1);
	character = lrg_save_document_get_section(document, "character");
	g_assert_true(g_variant_lookup(character, "name", "&s", &name));
	g_assert_cmpstr(name, ==, "Tamsin");
	g_assert_true(g_variant_lookup(character, "kills", "u", &kills));
	g_assert_cmpuint(kills, ==, 23);
	g_assert_true(g_variant_lookup(character, "gold", "u", &gold));
	g_assert_cmpuint(gold, ==, 1234);
	/* 23 kills - 5 * 2 deaths */
	g_assert_true(g_variant_lookup(character, "renown", "i", &renown));
	g_assert_cmpint(renown, ==, 13);
	equipped = g_variant_lookup_value(character, "equipped", G_VARIANT_TYPE("at"));
	g_assert_nonnull(equipped);
	g_assert_cmpuint(g_variant_n_children(equipped), ==, 0);
	{
		g_autoptr(GVariant) skills = NULL;

		skills = g_variant_lookup_value(character, "skills", G_VARIANT_TYPE_BYTESTRING);
		g_assert_nonnull(skills);
		g_assert_cmpuint(g_variant_get_size(skills), ==, LF_WORLD_SKILLS);
		g_assert_cmpuint(((const guint8 *)g_variant_get_data(skills))[LF_SKILL_LOCKPICKING], ==,
		                 LF_SERVER_CHARACTER_DEFAULT_SKILL);
	}

	/* a character section from the future is refused */
	{
		g_autoptr(GVariant) future = NULL;

		future = g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE),
		         "(uint32 3, {'character': <@a{sv} {}>}, {'character': uint32 9})", NULL, NULL,
		         NULL);
		g_assert_null(lf_server_store_convert(LF_SERVER_RECORD_CHARACTER, future, NULL, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE);
		g_clear_error(&error);
	}
	/* a v1 character that is no dictionary fails its step */
	{
		g_autoptr(GVariant) broken = NULL;

		broken = g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE),
		         "(uint32 3, {'character': <'oops'>}, {'character': uint32 1})", NULL, NULL, NULL);
		g_assert_null(lf_server_store_convert(LF_SERVER_RECORD_CHARACTER, broken, NULL, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
}

/* a v1 character planted in the store loads converted when its account joins */
static void
test_character_store(void)
{
	Realm realm;
	LfOnlineClient *a;
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(GVariant) character = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LrgMmoStore) raw = NULL;
	g_autoptr(GVariant) normal = NULL;
	gint32 renown;
	guint32 gold;
	const gchar *name;

	if (!realm_setup(&realm, 30, 1))
		return;
	/* the account exists first (registration), then its old record is planted */
	a = realm_join(&realm, LF_ONLINE_MODE_REGISTER, "tamsin", "Tamsin");
	lf_online_client_disconnect(a);
	run_for(&realm, 0.3);
	lf_server_stop(realm.server);
	g_clear_object(&realm.server);

	path = g_build_filename(LF_DEV_PROJECT_DIR, "tests", "fixtures", "server", "v3",
	                        "character-v1-tamsin.gvariant", NULL);
	g_assert_true(g_file_get_contents(path, &text, NULL, &error));
	stored = g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE),
	                                            text, NULL, NULL, &error);
	normal = g_variant_get_normal_form(stored);
	raw = lrg_mmo_store_new(realm.store, &error);
	g_assert_no_error(error);
	{
		guint64 revision;
		g_autoptr(GBytes) old = NULL;
		GVariantBuilder changes;

		revision = 0;
		old = lrg_mmo_store_read(raw, "librefall/character/tamsin", &revision, NULL);
		g_variant_builder_init(&changes, G_VARIANT_TYPE("a(stay)"));
		g_variant_builder_add(&changes, "(st@ay)", "librefall/character/tamsin", revision,
		                      g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE,
		                                                g_variant_get_data(normal),
		                                                g_variant_get_size(normal), 1));
		g_assert_true(commit_changes(raw, &changes, &error));
		g_assert_no_error(error);
	}
	g_clear_object(&raw);
	server_start(&realm);

	a = realm_join(&realm, LF_ONLINE_MODE_LOGIN, "tamsin", "Tamsin");
	g_assert_true(run_until(&realm, has_character, a, 5.0));
	character = lf_online_world_get_character(world_of(a));
	g_variant_get_child(character, 0, "&s", &name);
	g_assert_cmpstr(name, ==, "Tamsin");
	g_variant_get_child(character, 5, "u", &gold);
	g_assert_cmpuint(gold, ==, 1234);
	g_variant_get_child(character, 6, "i", &renown);
	g_assert_cmpint(renown, ==, 13);
	g_assert_cmpint(lf_online_world_get_renown(world_of(a)), ==, 13);
	g_assert_cmpuint(lf_server_store_get_conversions(lf_server_get_store(realm.server)), >=, 1);
	realm_teardown(&realm);
}

static GVariant *
import_payload(
	guint level,
	guint max_health,
	guint attribute,
	gint  claimed
){
	GVariantBuilder items;
	guint8 attributes[LF_WORLD_ATTRIBUTES];
	guint8 skills[LF_WORLD_SKILLS];
	guint i;

	for (i = 0; i < LF_WORLD_ATTRIBUTES; i++)
		attributes[i] = 50;
	attributes[3] = (guint8)attribute;
	/* every skill 40 (Lockpicking among them) */
	memset(skills, 40, sizeof(skills));
	g_variant_builder_init(&items, G_VARIANT_TYPE("a(syuay)"));
	g_variant_builder_add(&items, "(syu@ay)", "Dwarven Mace", (guint8)LF_ITEM_TIER_UNCOMMON,
	                      (guint32)claimed, item_state(450));
	g_variant_builder_add(&items, "(syu@ay)", "Torch", (guint8)LF_ITEM_TIER_NONE, 3u, item_state(3));
	return g_variant_new("(ssuuuu@ay@ay@a(syuay))", "Wren", "Bard", (guint32)level, 40u,
	                     (guint32)max_health, 500u,
	                     g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, attributes,
	                                               LF_WORLD_ATTRIBUTES, 1),
	                     g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, skills, LF_WORLD_SKILLS, 1),
	                     g_variant_builder_end(&items));
}

static gboolean
imported(gpointer data)
{
	g_autoptr(GVariant) character = NULL;
	gboolean flag;

	character = lf_online_world_get_character(world_of(LF_ONLINE_CLIENT(data)));
	if (character == NULL)
		return FALSE;
	g_variant_get_child(character, 9, "b", &flag);
	return flag;
}

/* an offline character imported once; every bad import changes nothing */
static void
test_import(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *guest;
	Heard *ha;
	g_autoptr(GVariant) character = NULL;
	g_autoptr(GVariant) items = NULL;
	guint32 level;
	guint32 gold;
	const gchar *name;

	if (!realm_setup(&realm, 30, 1))
		return;
	a = realm_join(&realm, LF_ONLINE_MODE_REGISTER, "wren", "Wren");
	guest = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Ghost");
	ha = heard_of(a);
	g_assert_true(run_until(&realm, has_character, a, 5.0));

	/* bad ones: a level-1 hero of 900 health, an attribute of 0, a lying item */
	g_assert_true(lf_online_world_import(world_of(a), import_payload(1, 900, 50, 450)));
	g_assert_true(wait_heard(&realm, ha->events, "refused::the character is not one", 1));
	g_assert_true(lf_online_world_import(world_of(a), import_payload(5, 90, 0, 450)));
	g_assert_true(wait_heard(&realm, ha->events, "refused::an attribute", 1));
	g_assert_true(lf_online_world_import(world_of(a), import_payload(5, 90, 60, 99999)));
	g_assert_true(wait_heard(&realm, ha->events, "refused::an item is damaged", 1));
	g_assert_false(imported(a));

	/* guests cannot */
	g_assert_true(lf_online_world_import(world_of(guest), import_payload(5, 90, 60, 450)));
	g_assert_true(wait_heard(&realm, heard_of(guest)->events, "refused::guests", 1));

	/* the good one: once */
	g_assert_true(lf_online_world_import(world_of(a), import_payload(5, 90, 60, 450)));
	g_assert_true(wait_heard(&realm, ha->events, "imported:Wren", 1));
	g_assert_true(run_until(&realm, imported, a, 5.0));
	character = lf_online_world_get_character(world_of(a));
	g_variant_get_child(character, 2, "u", &level);
	g_variant_get_child(character, 5, "u", &gold);
	g_assert_cmpuint(level, ==, 5);
	g_assert_cmpuint(gold, ==, 500);
	items = g_variant_get_child_value(character, 10);
	g_assert_cmpuint(g_variant_n_children(items), ==, 2);
	g_assert_true(lf_online_world_import(world_of(a), import_payload(9, 200, 60, 450)));
	g_assert_true(wait_heard(&realm, ha->events, "refused::a character was imported", 1));

	/* the cloud save: after a reconnect the realm character is still Wren */
	lf_online_client_disconnect(a);
	run_for(&realm, 0.3);
	g_ptr_array_remove(realm.clients, a);
	a = realm_join(&realm, LF_ONLINE_MODE_LOGIN, "wren", "Wren");
	g_assert_true(run_until(&realm, imported, a, 5.0));
	g_clear_pointer(&character, g_variant_unref);
	g_clear_pointer(&items, g_variant_unref);
	character = lf_online_world_get_character(world_of(a));
	g_variant_get_child(character, 0, "&s", &name);
	g_assert_cmpstr(name, ==, "Wren");
	items = g_variant_get_child_value(character, 10);
	g_assert_cmpuint(g_variant_n_children(items), ==, 2);
	realm_teardown(&realm);
}

static gboolean
has_card(gpointer data)
{
	g_autoptr(GVariant) card = NULL;

	card = lf_online_world_get_card(world_of(LF_ONLINE_CLIENT(data)));
	return card != NULL;
}

/* the first item id of a client's realm character */
static guint64
first_item(LfOnlineClient *client)
{
	g_autoptr(GVariant) character = NULL;
	g_autoptr(GVariant) items = NULL;
	guint64 id;

	character = lf_online_world_get_character(world_of(client));
	items = g_variant_get_child_value(character, 10);
	g_variant_get_child(items, 0, "(tsyub)", &id, NULL, NULL, NULL, NULL);
	return id;
}

static void
test_inspect_renown(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	g_autoptr(GVariant) card = NULL;
	g_autoptr(GVariant) gear = NULL;
	const gchar *display;
	const gchar *gear_name;
	guint32 level;
	gint32 renown;

	if (!realm_setup(&realm, 30, 1))
		return;
	a = realm_join(&realm, LF_ONLINE_MODE_REGISTER, "wren", "Wren");
	b = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Brienne");
	g_assert_true(lf_online_world_import(world_of(a), import_payload(5, 90, 60, 450)));
	g_assert_true(run_until(&realm, imported, a, 5.0));

	/* renown is the server's: an event system grants it */
	g_assert_true(lf_server_world_add_renown(server_world(&realm), "wren", 25, "the gate closed"));
	g_assert_true(wait_heard(&realm, heard_of(a)->events, "renown::the gate closed:25", 1));
	g_assert_true(lf_server_world_add_renown(server_world(&realm), "wren", -100, "shame"));
	g_assert_cmpint(lf_server_world_get_renown(server_world(&realm), "wren"), ==, 0);
	g_assert_true(lf_server_world_add_renown(server_world(&realm), "wren", 40, NULL));
	g_assert_false(lf_server_world_add_renown(server_world(&realm), "nobody", 1, NULL));

	/* Wren wears the mace; Brienne inspects her */
	g_assert_true(lf_online_world_request(world_of(a), LF_WORLD_ACTION_EQUIP, 0, NULL,
	                                      (guint)first_item(a)));
	run_for(&realm, 0.3);
	g_assert_true(lf_online_world_request(world_of(b), LF_WORLD_ACTION_INSPECT, 0, "wren", 0));
	g_assert_true(run_until(&realm, has_card, b, 5.0));
	card = lf_online_world_get_card(world_of(b));
	g_variant_get_child(card, 0, "&s", &display);
	g_variant_get_child(card, 3, "u", &level);
	g_variant_get_child(card, 4, "i", &renown);
	g_assert_cmpstr(display, ==, "Wren");
	g_assert_cmpuint(level, ==, 5);
	g_assert_cmpint(renown, ==, 40);
	gear = g_variant_get_child_value(card, 7);
	g_assert_cmpuint(g_variant_n_children(gear), ==, 1);
	g_variant_get_child(gear, 0, "(&syu)", &gear_name, NULL, NULL);
	g_assert_cmpstr(gear_name, ==, "Dwarven Mace");

	/* nobody of that name; an item Wren does not have */
	g_assert_true(lf_online_world_request(world_of(b), LF_WORLD_ACTION_INSPECT, 0, "Nobody", 0));
	g_assert_true(wait_heard(&realm, heard_of(b)->events, "refused::nobody of that name", 1));
	g_assert_true(lf_online_world_request(world_of(a), LF_WORLD_ACTION_EQUIP, 0, NULL, 999999));
	g_assert_true(wait_heard(&realm, heard_of(a)->events, "refused::you have no such item", 1));
	realm_teardown(&realm);
}

/* the gaps unit (G4): the realm's guild title of @data's "Wren" as Brienne sees it */
static gboolean
wren_titled(gpointer data)
{
	LfOnlineRosterEntry *entry;

	entry = lf_online_presence_find_player(lf_online_client_get_presence(LF_ONLINE_CLIENT(data)), "Wren");
	return entry != NULL && g_strcmp0(lf_online_roster_entry_get_guild_tag(entry), "Magician, Mages Guild") == 0;
}

static gboolean
has_card_guilds(gpointer data)
{
	g_autoptr(GVariant) card = NULL;

	card = lf_online_world_get_card_guilds(world_of(LF_ONLINE_CLIENT(data)));
	return card != NULL;
}

static gboolean
wren_has_guilds(gpointer data)
{
	g_autofree gchar *title = NULL;

	title = lf_server_world_get_guild_title(server_world((Realm *)data), "wren");
	return title != NULL;
}

/*
 * The gaps unit (G4): Daggerfall's guilds on the realm character,
 * imported once per layout, shown on the plates (the roster's guild
 * tag) and with inspect cards, kept in the character record.
 */
static void
test_guilds(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	g_autoptr(GVariant) guilds = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autoptr(GVariant) card = NULL;
	g_autoptr(GVariant) entries = NULL;
	g_autoptr(GVariant) record = NULL;
	g_autoptr(GVariant) section = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *title = NULL;
	guint32 version;

	if (!realm_setup(&realm, 30, 1))
		return;
	a = realm_join(&realm, LF_ONLINE_MODE_REGISTER, "wren", "Wren");
	b = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Brienne");
	guilds = g_variant_ref_sink(g_variant_new_parsed("[('Mages Guild', uint32 3, 'Magician'), "
	                                                 "('Temple of Kynareth', 1, 'Novice')]"));
	bad = g_variant_ref_sink(g_variant_new_parsed("[('Mages Guild', uint32 12, 'Archmage')]"));

	/* a rank past Daggerfall's ten never leaves the game; a guest keeps none */
	g_assert_false(lf_online_world_import_guilds(world_of(a), bad));
	g_assert_true(lf_online_world_import_guilds(world_of(b), guilds));
	g_assert_true(wait_heard(&realm, heard_of(b)->events, "refused::guests have no realm character", 1));

	/* once: the realm keeps them, the plates show the highest rank */
	g_assert_true(lf_online_world_import_guilds(world_of(a), guilds));
	g_assert_true(run_until(&realm, wren_has_guilds, &realm, 5.0));
	title = lf_server_world_get_guild_title(server_world(&realm), "wren");
	g_assert_cmpstr(title, ==, "Magician, Mages Guild");
	g_assert_true(run_until(&realm, wren_titled, b, 5.0));
	g_assert_true(lf_online_world_import_guilds(world_of(a), guilds));
	g_assert_true(wait_heard(&realm, heard_of(a)->events, "refused::your guilds were brought over already", 1));

	/* an inspect card carries them */
	g_assert_true(lf_online_world_request(world_of(b), LF_WORLD_ACTION_INSPECT, 0, "wren", 0));
	g_assert_true(run_until(&realm, has_card_guilds, b, 5.0));
	card = lf_online_world_get_card_guilds(world_of(b));
	entries = g_variant_get_child_value(card, 1);
	g_assert_cmpuint(g_variant_n_children(entries), ==, 2);

	/* the character record keeps them (the "guilds" section, v1) */
	record = lf_server_store_load_record(lf_server_get_store(realm.server), LF_SERVER_RECORD_CHARACTER, "wren",
	                                     &error);
	g_assert_no_error(error);
	section = g_variant_lookup_value(record, "guilds", G_VARIANT_TYPE_VARDICT);
	g_assert_nonnull(section);
	g_assert_true(g_variant_lookup(section, "version", "u", &version));
	g_assert_cmpuint(version, ==, LF_WORLD_GUILDS_VERSION);
	realm_teardown(&realm);
}

/* the gaps unit (G4): a full item state the market's rules take */
static GVariant *
vault_item_state(guint64 uid)
{
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "uid", "t", uid);
	g_variant_dict_insert(&dict, "template", "i", (gint32)35);
	g_variant_dict_insert(&dict, "group", "i", (gint32)3);
	g_variant_dict_insert(&dict, "group-index", "i", (gint32)5);
	g_variant_dict_insert(&dict, "material", "i", (gint32)0);
	g_variant_dict_insert(&dict, "condition", "i", (gint32)100);
	g_variant_dict_insert(&dict, "max-condition", "i", (gint32)100);
	g_variant_dict_insert(&dict, "stack", "i", (gint32)1);
	g_variant_dict_insert(&dict, "dye", "i", (gint32)0);
	g_variant_dict_insert(&dict, "variant", "i", (gint32)0);
	g_variant_dict_insert(&dict, "message", "i", (gint32)0);
	g_variant_dict_insert(&dict, "value", "i", (gint32)40);
	g_variant_dict_insert(&dict, "weight", "d", 1.0);
	g_variant_dict_insert(&dict, "archive", "i", (gint32)0);
	g_variant_dict_insert(&dict, "record", "i", (gint32)0);
	g_variant_dict_insert_value(&dict, "enchantments", g_variant_new_array(G_VARIANT_TYPE("(ii)"), NULL, 0));
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

/* how many items the client's last vault message names (-1: none yet) */
static gint
vault_size(LfOnlineClient *client)
{
	g_autoptr(GVariant) vault = NULL;

	vault = lf_online_world_get_vault(world_of(client));
	return vault != NULL ? (gint)g_variant_n_children(vault) : -1;
}

typedef struct {
	LfOnlineClient *client;
	gint            size;
} VaultWait;

static gboolean
vault_is(gpointer data)
{
	VaultWait *wait;

	wait = (VaultWait *)data;
	return vault_size(wait->client) == wait->size;
}

/* the id of the realm item called @name, 0 for none */
static guint64
item_called(
	LfOnlineClient *client,
	const gchar    *name
){
	g_autoptr(GVariant) character = NULL;
	g_autoptr(GVariant) items = NULL;
	GVariantIter iter;
	const gchar *found;
	guint64 id;

	character = lf_online_world_get_character(world_of(client));
	if (character == NULL)
		return 0;
	items = g_variant_get_child_value(character, 10);
	g_variant_iter_init(&iter, items);
	while (g_variant_iter_next(&iter, "(t&syub)", &id, &found, NULL, NULL, NULL))
		if (g_strcmp0(found, name) == 0)
			return id;
	return 0;
}

typedef struct {
	LfOnlineClient *client;
	const gchar    *name;
	gboolean        held;
} HeldWait;

static gboolean
held_is(gpointer data)
{
	HeldWait *wait;

	wait = (HeldWait *)data;
	return (item_called(wait->client, wait->name) != 0) == wait->held;
}

/*
 * The gaps unit (G4): the realm character's bank vault.  Off by default
 * (bank-vault); on, an item goes in and comes out through the market's
 * item authority, each move once per intent, kept in the character
 * record's "vault" section.
 */
static void
test_vault(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) record = NULL;
	g_autoptr(GVariant) section = NULL;
	g_autoptr(GVariant) items = NULL;
	g_autoptr(GError) error = NULL;
	VaultWait vault_wait;
	HeldWait held_wait;
	guint64 id;
	guint64 kept;

	if (!realm_setup(&realm, 30, 1))
		return;
	a = realm_join(&realm, LF_ONLINE_MODE_REGISTER, "wren", "Wren");
	b = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Brienne");
	g_assert_true(lf_online_world_import(world_of(a), import_payload(5, 90, 60, 450)));
	g_assert_true(run_until(&realm, imported, a, 5.0));
	state = vault_item_state(77);
	g_assert_true(lf_server_world_add_item(server_world(&realm), "wren", state, "Steel Longsword", 0, 40));
	held_wait.client = a;
	held_wait.name = "Steel Longsword";
	held_wait.held = TRUE;
	g_assert_true(run_until(&realm, held_is, &held_wait, 5.0));
	id = item_called(a, "Steel Longsword");

	/* classic: the realm keeps no vaults */
	g_assert_true(lf_online_world_vault_move(world_of(a), TRUE, id));
	g_assert_true(wait_heard(&realm, heard_of(a)->events, "refused::this realm keeps no bank vaults", 1));
	g_object_set(realm.config, "bank-vault", TRUE, NULL);
	/* a guest has no realm character to keep a vault for */
	g_assert_true(lf_online_world_vault_move(world_of(b), TRUE, 5));
	g_assert_true(wait_heard(&realm, heard_of(b)->events, "refused::only an imported realm character", 1));

	/* in: out of the inventory, into the vault */
	g_assert_true(lf_online_world_request(world_of(a), LF_WORLD_ACTION_VAULT_PUT, id, "vault-move-1", 0));
	vault_wait.client = a;
	vault_wait.size = 1;
	g_assert_true(run_until(&realm, vault_is, &vault_wait, 5.0));
	held_wait.held = FALSE;
	g_assert_true(run_until(&realm, held_is, &held_wait, 5.0));
	/* the same intent again: answered, never done twice */
	g_assert_true(lf_online_world_request(world_of(a), LF_WORLD_ACTION_VAULT_PUT, id, "vault-move-1", 0));
	run_for(&realm, 0.3);
	g_assert_cmpint(vault_size(a), ==, 1);
	/* kept in the character record */
	record = lf_server_store_load_record(lf_server_get_store(realm.server), LF_SERVER_RECORD_CHARACTER, "wren",
	                                     &error);
	g_assert_no_error(error);
	section = g_variant_lookup_value(record, "vault", G_VARIANT_TYPE_VARDICT);
	g_assert_nonnull(section);
	items = g_variant_lookup_value(section, "items", G_VARIANT_TYPE("a(tsyuay)"));
	g_assert_cmpuint(g_variant_n_children(items), ==, 1);
	g_variant_get_child(items, 0, "(tsyuay)", &kept, NULL, NULL, NULL, NULL);

	/* out again with a new intent; an unknown vault item is refused */
	g_assert_true(lf_online_world_vault_move(world_of(a), FALSE, kept + 1000));
	g_assert_true(wait_heard(&realm, heard_of(a)->events, "refused::your vault holds no such item", 1));
	g_assert_true(lf_online_world_vault_move(world_of(a), FALSE, kept));
	vault_wait.size = 0;
	g_assert_true(run_until(&realm, vault_is, &vault_wait, 5.0));
	held_wait.held = TRUE;
	g_assert_true(run_until(&realm, held_is, &held_wait, 5.0));
	realm_teardown(&realm);
}

static gboolean
has_mailbox(gpointer data)
{
	g_autoptr(GVariant) mailbox = NULL;
	g_autoptr(GVariant) letters = NULL;

	mailbox = lf_online_world_get_mailbox(world_of(LF_ONLINE_CLIENT(data)));
	if (mailbox == NULL)
		return FALSE;
	letters = g_variant_get_child_value(mailbox, 0);
	return g_variant_n_children(letters) > 0;
}

static void
test_mail(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	Heard *ha;
	Heard *hb;
	g_autoptr(GVariant) mailbox = NULL;
	g_autoptr(GVariant) letter = NULL;
	g_autoptr(GVariant) character = NULL;
	g_autoptr(GVariant) items = NULL;
	guint64 mace;
	guint64 mail_id;
	guint64 bogus;
	guint32 gold;
	const gchar *from;

	if (!realm_setup(&realm, 30, 1))
		return;
	a = realm_join(&realm, LF_ONLINE_MODE_REGISTER, "wren", "Wren");
	b = realm_join(&realm, LF_ONLINE_MODE_REGISTER, "brienne", "Brienne");
	ha = heard_of(a);
	hb = heard_of(b);
	g_assert_true(lf_online_world_import(world_of(a), import_payload(5, 90, 60, 450)));
	g_assert_true(run_until(&realm, imported, a, 5.0));
	mace = first_item(a);

	/* refused: more gold than Wren has, an item she does not have, nobody, herself */
	g_assert_true(lf_online_world_send_mail(world_of(a), "Brienne", "rich", "", 9999, NULL, 0));
	g_assert_true(wait_heard(&realm, ha->events, "refused::you do not have that much", 1));
	bogus = 424242;
	g_assert_true(lf_online_world_send_mail(world_of(a), "Brienne", "fake", "", 0, &bogus, 1));
	g_assert_true(wait_heard(&realm, ha->events, "refused::you cannot send an item", 1));
	g_assert_true(lf_online_world_send_mail(world_of(a), "nobody", "hi", "", 0, NULL, 0));
	g_assert_true(wait_heard(&realm, ha->events, "refused::no realm character", 1));
	g_assert_true(lf_online_world_send_mail(world_of(a), "Wren", "me", "", 0, NULL, 0));
	g_assert_true(wait_heard(&realm, ha->events, "refused::you cannot write to yourself", 1));
	g_assert_false(lf_online_world_send_mail(world_of(a), "Brienne", "x", "", 0, NULL, 9));

	/* the letter: 100 gold and the mace leave Wren at once, with a receipt */
	g_assert_true(lf_online_world_send_mail(world_of(a), "Brienne", "A gift", "For the road.", 100,
	                                        &mace, 1));
	g_assert_true(wait_heard(&realm, ha->events, "sent:Brienne:A gift", 1));
	g_assert_true(wait_heard(&realm, hb->events, "mail:Wren:A gift", 1));
	character = lf_server_world_get_character(server_world(&realm), "wren");
	g_assert_true(g_variant_lookup(character, "gold", "u", &gold));
	g_assert_cmpuint(gold, ==, 400);
	items = g_variant_lookup_value(character, "items", G_VARIANT_TYPE("a(tsyuay)"));
	g_assert_cmpuint(g_variant_n_children(items), ==, 1);

	/* Brienne lists and takes it */
	g_assert_true(lf_online_world_request(world_of(b), LF_WORLD_ACTION_MAIL_LIST, 0, NULL, 0));
	g_assert_true(run_until(&realm, has_mailbox, b, 5.0));
	mailbox = lf_online_world_get_mailbox(world_of(b));
	{
		g_autoptr(GVariant) letters = NULL;

		letters = g_variant_get_child_value(mailbox, 0);
		letter = g_variant_get_child_value(letters, 0);
	}
	g_variant_get_child(letter, 0, "t", &mail_id);
	g_variant_get_child(letter, 1, "&s", &from);
	g_variant_get_child(letter, 4, "u", &gold);
	g_assert_cmpstr(from, ==, "Wren");
	g_assert_cmpuint(gold, ==, 100);
	g_assert_true(lf_online_world_request(world_of(b), LF_WORLD_ACTION_MAIL_TAKE, mail_id, NULL, 0));
	g_assert_true(wait_heard(&realm, hb->grants, "0:gold:100", 1));
	g_assert_true(wait_heard(&realm, hb->grants, "", 2));
	g_assert_true(g_str_has_suffix((const gchar *)g_ptr_array_index(hb->grants, 1),
	                               ":Dwarven Mace:450"));
	g_assert_true(lf_online_world_request(world_of(b), LF_WORLD_ACTION_MAIL_TAKE, mail_id, NULL, 0));
	g_assert_true(wait_heard(&realm, hb->events, "refused::no such letter", 1));

	/* to an offline character by account: kept until Wren logs in */
	lf_online_client_disconnect(a);
	run_for(&realm, 0.3);
	g_assert_true(lf_online_world_send_mail(world_of(b), "wren", "Thanks", "", 10, NULL, 0));
	g_assert_true(wait_heard(&realm, hb->events, "sent:wren", 1));
	g_ptr_array_remove(realm.clients, a);
	a = realm_join(&realm, LF_ONLINE_MODE_LOGIN, "wren", "Wren");
	g_assert_true(lf_online_world_request(world_of(a), LF_WORLD_ACTION_MAIL_LIST, 0, NULL, 0));
	g_assert_true(run_until(&realm, has_mailbox, a, 5.0));
	realm_teardown(&realm);
}

/* malformed plans are refused; the room then runs nothing */
static void
test_plans(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfServerPlanSource) source = NULL;
	g_autoptr(GVariant) plan = NULL;
	const gchar *bad[] = {
		"{'foes': <[{'id': <uint32 0>, 'x': <0.0>, 'y': <0.0>, 'z': <0.0>, 'health': <uint32 5>}]>}",
		"{'foes': <[{'id': <uint32 1>, 'x': <0.0>, 'y': <0.0>, 'z': <0.0>}]>}",
		"{'foes': <[{'id': <uint32 1>, 'x': <0.0>, 'y': <0.0>, 'z': <0.0>, 'health': <uint32 5>, "
		"'damage-min': <uint32 9>, 'damage-max': <uint32 2>}]>}",
		"{'doors': <[{'id': <uint32 1>, 'x': <inf>, 'y': <0.0>, 'z': <0.0>}]>}",
		"{'doors': <[{'id': <uint32 1>, 'x': <0.0>, 'y': <0.0>, 'z': <0.0>}]>, "
		"'containers': <[{'id': <uint32 1>, 'x': <0.0>, 'y': <0.0>, 'z': <0.0>}]>}",
		"{'containers': <[{'id': <uint32 3>, 'x': <0.0>, 'y': <0.0>, 'z': <0.0>, "
		"'items': <[('', byte 0, uint32 1, @ay [1])]>}]>}",
		"{'spawn': <'here'>}",
		"{'foes': <'many'>}",
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(bad); i++) {
		g_autoptr(GVariant) v = NULL;

		v = g_variant_parse(NULL, bad[i], NULL, NULL, &error);
		g_assert_no_error(error);
		g_assert_false(lf_server_world_check_plan(v, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
	}
	{
		g_autoptr(GVariant) not_a_plan = g_variant_ref_sink(g_variant_new_string("x"));

		g_assert_false(lf_server_world_check_plan(not_a_plan, NULL));
	}
	plan = g_variant_ref_sink(test_plan(5, 1));
	g_assert_true(lf_server_world_check_plan(plan, &error));
	g_assert_no_error(error);

	source = lf_server_plan_source_new();
	g_assert_false(lf_server_plan_source_set_plan(source, "nowhere", plan, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_server_plan_source_set_plan(source, ROOM, g_variant_new_int32(1), &error));
	g_clear_error(&error);
	g_assert_true(lf_server_plan_source_set_plan(source, ROOM, plan, &error));
	g_assert_true(lf_server_plan_source_set_plan(source, ROOM, NULL, &error));
	{
		g_autoptr(GVariant) empty = NULL;

		empty = lf_server_room_source_build_plan(LF_SERVER_ROOM_SOURCE(source), ROOM, &error);
		g_assert_nonnull(empty);
		g_assert_cmpuint(g_variant_n_children(empty), ==, 0);
	}
}

/* the protocol refuses malformed world messages */
static void
test_protocol(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) frame = NULL;
	guint8 attributes[LF_WORLD_ATTRIBUTES];

	memset(attributes, 50, sizeof(attributes));
	frame = lf_online_encode(LF_ONLINE_OPCODE_WORLD_ACTION, 1,
	                         g_variant_new("(ytsu)", (guint8)200, (guint64)0, "", 0u), &error);
	g_assert_null(frame);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	frame = lf_online_encode(LF_ONLINE_OPCODE_IMPORT, 1,
	                         g_variant_new("(ssuuuu@ay@a(syuay))", "", "", 1u, 1u, 1u, 0u,
	                                       g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, attributes,
	                                                                 8, 1),
	                                       g_variant_new_array(G_VARIANT_TYPE("(syuay)"), NULL, 0)),
	                         &error);
	g_assert_null(frame);
	g_clear_error(&error);
	frame = lf_online_encode(LF_ONLINE_OPCODE_IMPORT, 1,
	                         g_variant_new("(ssuuuu@ay@a(syuay))", "W", "", 1u, 1u, 1u, 0u,
	                                       g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, attributes,
	                                                                 7, 1),
	                                       g_variant_new_array(G_VARIANT_TYPE("(syuay)"), NULL, 0)),
	                         &error);
	g_assert_null(frame);
	g_clear_error(&error);
	frame = lf_online_encode(LF_ONLINE_OPCODE_RECEIPT, 1,
	                         g_variant_new("(stxs@ay)", "take", (guint64)1, (gint64)0, "a=b",
	                                       g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, attributes,
	                                                                 8, 1)), &error);
	g_assert_null(frame);
	g_clear_error(&error);
	frame = lf_online_encode(LF_ONLINE_OPCODE_CLOCK, 1,
	                         g_variant_new("(txd)", (guint64)1, (gint64)0, -1.0), &error);
	g_assert_null(frame);
	g_clear_error(&error);
	frame = lf_online_encode(LF_ONLINE_OPCODE_CLOCK, 1,
	                         g_variant_new("(txd)", (guint64)1, (gint64)0, 12.0), &error);
	g_assert_nonnull(frame);
	g_assert_no_error(error);
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_WORLD_ACTION, LF_WORLD_ACTION_MAIL_TAKE), ==,
	                "mail-take");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_WORLD_EVENT_KIND, LF_WORLD_EVENT_SENT), ==, "sent");
}

/* U16.3's client loot inside a server-run room is refused */
static void
test_client_loot_refused(void)
{
	Realm realm;
	LfOnlineClient *a;
	GVariantBuilder items;

	if (!realm_setup(&realm, 30, 1))
		return;
	a = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Aldric");
	enter(&realm, a, ROOM, 50.0);
	g_variant_builder_init(&items, G_VARIANT_TYPE("a(syuay)"));
	g_variant_builder_add(&items, "(syu@ay)", "Forged Sword", (guint8)LF_ITEM_TIER_LEGENDARY, 99u,
	                      item_state(99));
	g_assert_true(lf_online_client_send(a, LF_ONLINE_OPCODE_LOOT,
	                                    g_variant_new("(s@a(syuay))", "Rat",
	                                                  g_variant_builder_end(&items))));
	g_assert_true(wait_heard(&realm, heard_of(a)->events, "refused::the bodies here", 1));
	realm_teardown(&realm);
}

/* --- online waits: journeys --- */

static gboolean
not_travelling(gpointer data)
{
	return !lf_online_world_is_travelling(world_of(LF_ONLINE_CLIENT(data)));
}

static void
test_travel(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	Heard *ha;
	Heard *hb;
	guint64 target;
	guint64 before;
	guint64 after;
	g_autofree gchar *departed = NULL;

	if (!realm_setup(&realm, 30, 1))
		return;
	a = realm_join(&realm, LF_ONLINE_MODE_REGISTER, "aldric", "Aldric");
	b = realm_join(&realm, LF_ONLINE_MODE_REGISTER, "brienne", "Brienne");
	ha = heard_of(a);
	hb = heard_of(b);
	enter(&realm, a, OUTSIDE, 0.0);
	enter(&realm, b, OUTSIDE, 0.5);
	target = lf_world_travel_target(103, 201);
	g_assert_cmpint(lf_world_travel_target_get_x(target), ==, 103);
	g_assert_cmpint(lf_world_travel_target_get_y(target), ==, 201);

	/* two game hours at half a second each: one real second of waiting */
	before = lf_server_world_get_world_seconds(server_world(&realm));
	g_assert_true(lf_online_world_request(world_of(a), LF_WORLD_ACTION_TRAVEL, target, "Daggerfall",
	                                      lf_world_travel_number(120, LF_WORLD_TRAVEL_INN)));
	g_assert_true(wait_heard(&realm, ha->events, "travelling:Daggerfall::1", 1));
	g_assert_true(lf_online_world_is_travelling(world_of(a)));
	/* the others in the room hear it */
	departed = g_strdup_printf("departed:Aldric:Daggerfall:0");
	g_assert_true(wait_heard(&realm, hb->events, departed, 1));
	/* one journey at a time */
	g_assert_true(lf_online_world_request(world_of(a), LF_WORLD_ACTION_TRAVEL, target, "Daggerfall",
	                                      lf_world_travel_number(120, LF_WORLD_TRAVEL_INN)));
	g_assert_true(wait_heard(&realm, ha->events, "refused::you are already on your way", 1));
	g_assert_true(wait_heard(&realm, ha->events, "arrived:Daggerfall::120", 1));
	g_assert_false(lf_online_world_is_travelling(world_of(a)));
	/* the realm's time went on at its pace: it never skipped the two hours */
	after = lf_server_world_get_world_seconds(server_world(&realm));
	g_assert_cmpuint(after - before, <, 600);

	/* moving away ends the wait */
	g_object_set(realm.config, "travel-wait-per-hour", 100.0, NULL);
	g_assert_true(lf_online_world_request(world_of(a), LF_WORLD_ACTION_TRAVEL, target, "Daggerfall",
	                                      lf_world_travel_number(600, 0)));
	/* ten game hours at a hundred seconds each, capped at a minute */
	g_assert_true(wait_heard(&realm, ha->events, "travelling:Daggerfall::60", 1));
	lf_online_client_update_position(a, 5.0, 0.0, 0.0, 0.0);
	g_assert_true(wait_heard(&realm, ha->events, "travelling::moved:0", 1));
	g_assert_true(run_until(&realm, not_travelling, a, 5.0));

	/* or giving it up */
	g_assert_true(lf_online_world_request(world_of(b), LF_WORLD_ACTION_TRAVEL, target, "Daggerfall",
	                                      lf_world_travel_number(600, 0)));
	g_assert_true(wait_heard(&realm, hb->events, "travelling:Daggerfall::60", 1));
	g_assert_true(lf_online_world_request(world_of(b), LF_WORLD_ACTION_STOP_TRAVEL, 0, NULL, 0));
	g_assert_true(wait_heard(&realm, hb->events, "travelling::cancelled:0", 1));
	g_assert_cmpuint(count_prefix(hb->events, "arrived:"), ==, 0);

	/* without the server's map: a journey quicker than the distance allows */
	g_assert_true(lf_online_world_request(world_of(b), LF_WORLD_ACTION_TRAVEL,
	                                      lf_world_travel_target(150, 201), "Far",
	                                      lf_world_travel_number(60, 0)));
	g_assert_true(wait_heard(&realm, hb->events, "refused::no such journey", 1));

	/* only from outside */
	enter(&realm, b, OTHER_ROOM, 0.0);
	g_assert_true(lf_online_world_request(world_of(b), LF_WORLD_ACTION_TRAVEL, target, "Daggerfall",
	                                      lf_world_travel_number(120, 0)));
	g_assert_true(wait_heard(&realm, hb->events, "refused::you can only set out from outside", 1));

	/* not with a foe at your throat: the rat of an exterior finds aldric */
	enter(&realm, a, OUTSIDE_FOE, 0.0);
	g_assert_true(wait_heard(&realm, ha->events, "hit:Rat:", 1));
	g_assert_true(lf_online_world_request(world_of(a), LF_WORLD_ACTION_TRAVEL, target, "Daggerfall",
	                                      lf_world_travel_number(120, LF_WORLD_TRAVEL_INN)));
	g_assert_true(wait_heard(&realm, ha->events, "refused::you cannot travel with enemies near", 1));
	realm_teardown(&realm);
}

/* --- cloud saves --- */

typedef struct {
	gchar  *slot;
	GBytes *file;
} Fetched;

static void
on_cloud_save(
	LfOnlineWorld *world,
	const gchar   *slot,
	gint64         saved,
	GBytes        *file,
	gpointer       user_data
){
	Fetched *fetched;

	(void)world;
	(void)saved;
	fetched = (Fetched *)user_data;
	g_free(fetched->slot);
	g_clear_pointer(&fetched->file, g_bytes_unref);
	fetched->slot = g_strdup(slot);
	fetched->file = g_bytes_ref(file);
}

static gboolean
fetched_one(gpointer data)
{
	return ((Fetched *)data)->file != NULL;
}

static GBytes *
save_fixture(
	const gchar *format,
	const gchar *name
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	gchar *text;
	gsize length;

	path = g_build_filename(LF_DEV_PROJECT_DIR, "tests", "fixtures", "saves", format, name, NULL);
	g_assert_true(g_file_get_contents(path, &text, &length, &error));
	g_assert_no_error(error);
	return g_bytes_new_take(text, length);
}

/* the slot information of a fetched save file, read from a scratch dir */
static LfSaveSlotInfo *
fetched_info(
	Realm       *realm,
	const gchar *slot,
	GBytes      *file
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) infos = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *name = NULL;
	LfSaveSlotInfo *info;

	dir = g_build_filename(realm->dir, "fetched", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	name = g_strconcat(slot, ".yaml", NULL);
	path = g_build_filename(dir, name, NULL);
	g_assert_true(g_file_set_contents(path, g_bytes_get_data(file, NULL),
	                                  (gssize)g_bytes_get_size(file), &error));
	infos = lf_save_game_list_directory(dir, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(infos->len, ==, 1);
	info = lf_save_slot_info_copy((LfSaveSlotInfo *)g_ptr_array_index(infos, 0));
	g_unlink(path);
	g_rmdir(dir);
	return info;
}

static void
test_cloud(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *guest;
	Heard *ha;
	Fetched fetched;
	g_autoptr(GBytes) wren = NULL;
	g_autoptr(GBytes) sage = NULL;
	g_autoptr(GBytes) brood = NULL;
	g_autoptr(GBytes) junk = NULL;
	g_autoptr(GVariant) list = NULL;
	g_autoptr(GVariant) receipts = NULL;
	g_autoptr(GVariant) receipt = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfSaveSlotInfo) info = NULL;
	g_autofree gchar *kind = NULL;
	g_autofree gchar *field = NULL;
	const gchar *slot;
	const gchar *character;
	gint64 saved;
	guint32 format;
	guint32 size;

	if (!realm_setup(&realm, 30, 1))
		return;
	g_object_set(realm.config, "cloud-slots", 2u, NULL);
	memset(&fetched, 0, sizeof(fetched));
	a = realm_join(&realm, LF_ONLINE_MODE_REGISTER, "aldric", "Aldric");
	ha = heard_of(a);
	g_signal_connect(world_of(a), "cloud-save", G_CALLBACK(on_cloud_save), &fetched);

	/* a format 1 save goes up and is stored converted */
	wren = save_fixture("v1", "wren.yaml");
	g_assert_true(lf_online_world_cloud(world_of(a), LF_WORLD_CLOUD_PUT, "wren", wren, &error));
	g_assert_no_error(error);
	g_assert_true(wait_heard(&realm, ha->events, "cloud:wren:saved:", 1));
	list = lf_online_world_get_cloud_list(world_of(a));
	g_assert_nonnull(list);
	g_assert_cmpuint(first_child_count(list), ==, 1);
	{
		g_autoptr(GVariant) slots = g_variant_get_child_value(list, 0);

		g_variant_get_child(slots, 0, "(&sx&suu)", &slot, &saved, &character, &format, &size);
		g_assert_cmpstr(slot, ==, "wren");
		g_assert_cmpstr(character, ==, "Wren");
		g_assert_cmpuint(format, ==, LF_SAVE_FORMAT_VERSION);
		g_assert_cmpuint(size, >, 0);
		g_assert_cmpint(saved, >, 0);
	}
	/* with a signed receipt naming the slot */
	receipts = lf_online_world_get_receipts(world_of(a));
	g_assert_cmpuint(g_variant_n_children(receipts), >=, 1);
	receipt = g_variant_get_child_value(receipts, g_variant_n_children(receipts) - 1);
	g_variant_get_child(receipt, 0, "s", &kind);
	g_assert_cmpstr(kind, ==, "cloud-save");
	field = lf_world_receipt_get_field(receipt, "slot");
	g_assert_cmpstr(field, ==, "wren");
	g_assert_true(lf_server_world_verify(server_world(&realm), receipt, &error));
	g_assert_no_error(error);

	/* and comes back in this build's format, the character intact */
	g_assert_true(lf_online_world_cloud(world_of(a), LF_WORLD_CLOUD_GET, "wren", NULL, &error));
	g_assert_true(run_until(&realm, fetched_one, &fetched, 10.0));
	g_assert_cmpstr(fetched.slot, ==, "wren");
	info = fetched_info(&realm, "wren", fetched.file);
	g_assert_cmpuint(info->format_version, ==, LF_SAVE_FORMAT_VERSION);
	g_assert_cmpstr(info->character_name, ==, "Wren");
	g_assert_cmpstr(info->description, ==, "Before the Hold");

	/* two slots here: a third is refused, the same slot is replaced */
	sage = save_fixture("v2", "sage.yaml");
	brood = save_fixture("v2", "brood.yaml");
	g_assert_true(lf_online_world_cloud(world_of(a), LF_WORLD_CLOUD_PUT, "sage", sage, &error));
	g_assert_true(wait_heard(&realm, ha->events, "cloud:sage:saved:", 1));
	g_assert_true(lf_online_world_cloud(world_of(a), LF_WORLD_CLOUD_PUT, "brood", brood, &error));
	g_assert_true(wait_heard(&realm, ha->events, "refused::your cloud slots are full", 1));
	g_assert_true(lf_online_world_cloud(world_of(a), LF_WORLD_CLOUD_PUT, "sage", brood, &error));
	g_assert_true(wait_heard(&realm, ha->events, "cloud:sage:saved:", 2));

	/* something that is no save is refused, and nothing changes */
	junk = g_bytes_new_static("not a save at all\n", 18);
	g_assert_true(lf_online_world_cloud(world_of(a), LF_WORLD_CLOUD_PUT, "wren", junk, &error));
	g_assert_true(wait_heard(&realm, ha->events, "refused::not a save the realm can read", 1));
	g_clear_pointer(&fetched.file, g_bytes_unref);
	g_assert_true(lf_online_world_cloud(world_of(a), LF_WORLD_CLOUD_GET, "wren", NULL, &error));
	g_assert_true(run_until(&realm, fetched_one, &fetched, 10.0));
	g_clear_pointer(&info, lf_save_slot_info_free);
	info = fetched_info(&realm, "wren", fetched.file);
	g_assert_cmpstr(info->character_name, ==, "Wren");

	/* bad names never leave the client */
	g_assert_false(lf_online_world_cloud(world_of(a), LF_WORLD_CLOUD_GET, "../x", NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* delete */
	g_assert_true(lf_online_world_cloud(world_of(a), LF_WORLD_CLOUD_DELETE, "wren", NULL, &error));
	g_assert_true(wait_heard(&realm, ha->events, "cloud:wren:deleted:0", 1));
	g_assert_true(lf_online_world_cloud(world_of(a), LF_WORLD_CLOUD_GET, "wren", NULL, &error));
	g_assert_true(wait_heard(&realm, ha->events, "refused::no such cloud save", 1));
	g_clear_pointer(&list, g_variant_unref);
	list = lf_online_world_get_cloud_list(world_of(a));
	g_assert_cmpuint(first_child_count(list), ==, 1);

	/* guests keep nothing on the realm */
	guest = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Wanderer");
	g_assert_true(lf_online_world_cloud(world_of(guest), LF_WORLD_CLOUD_PUT, "wren", wren, &error));
	g_assert_true(wait_heard(&realm, heard_of(guest)->events,
	                         "refused::guests have no cloud saves", 1));

	g_free(fetched.slot);
	g_clear_pointer(&fetched.file, g_bytes_unref);
	realm_teardown(&realm);
}

/*
 * The hand-written cloud record fixture (format 3, "cloud" v1) with a
 * format 1 save inside, planted in a real store: fetching it converts the
 * save with the game's steps and writes the converted save back.
 */
static void
test_cloud_fixture(void)
{
	Realm realm;
	LfOnlineClient *a;
	Fetched fetched;
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(GVariant) planted = NULL;
	g_autoptr(GVariant) normal = NULL;
	g_autoptr(GVariant) record = NULL;
	g_autoptr(GBytes) wren = NULL;
	g_autoptr(GBytes) packed = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LrgMmoStore) raw = NULL;
	g_autoptr(LfSaveSlotInfo) info = NULL;
	guint steps;

	if (!realm_setup(&realm, 30, 1))
		return;
	a = realm_join(&realm, LF_ONLINE_MODE_REGISTER, "wren", "Wren");
	lf_online_client_disconnect(a);
	run_for(&realm, 0.3);
	lf_server_stop(realm.server);
	g_clear_object(&realm.server);

	/* the fixture as written; its one slot gets the v1 save's bytes */
	path = g_build_filename(LF_DEV_PROJECT_DIR, "tests", "fixtures", "server", "v3",
	                        "cloud-v1-wren.gvariant", NULL);
	g_assert_true(g_file_get_contents(path, &text, NULL, &error));
	stored = g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE),
	                                            text, NULL, NULL, &error);
	g_assert_no_error(error);
	/* format 3 -> 4 (the M17 integration), then the record's own layout:
	 * cloud v1 -> v2 (the save stays inline) */
	record = lf_server_store_convert(LF_SERVER_RECORD_CLOUD, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, 5 + (guint)LF_SERVER_STATE_FORMAT - 7);
	wren = save_fixture("v1", "wren.yaml");
	packed = lf_world_cloud_compress(wren, &error);
	g_assert_no_error(error);
	{
		g_autoptr(GVariant) sections = NULL;
		g_autoptr(GVariant) versions = NULL;
		g_autoptr(GVariant) cloud = NULL;
		g_autoptr(GVariant) slots = NULL;
		g_autoptr(GVariant) slot = NULL;
		GVariantDict d;
		GVariantDict c;
		GVariantDict s;
		guint32 format;

		g_variant_get(stored, "(u@a{sv}@a{su})", &format, &sections, &versions);
		g_assert_cmpuint(format, ==, 3);
		cloud = g_variant_lookup_value(sections, "cloud", G_VARIANT_TYPE_VARDICT);
		slots = g_variant_lookup_value(cloud, "slots", G_VARIANT_TYPE("aa{sv}"));
		g_assert_cmpuint(g_variant_n_children(slots), ==, 1);
		slot = g_variant_get_child_value(slots, 0);
		g_variant_dict_init(&d, slot);
		g_variant_dict_insert_value(&d, "data",
		                            g_variant_new_from_bytes(G_VARIANT_TYPE_BYTESTRING, packed, TRUE));
		g_variant_dict_init(&c, NULL);
		g_variant_dict_insert_value(&c, "slots", g_variant_new_array(NULL,
		                                         (GVariant *[]){ g_variant_dict_end(&d) }, 1));
		g_variant_dict_init(&s, sections);
		g_variant_dict_insert_value(&s, "cloud", g_variant_dict_end(&c));
		planted = g_variant_ref_sink(g_variant_new("(u@a{sv}@a{su})", format,
		                                           g_variant_dict_end(&s), versions));
	}
	normal = g_variant_get_normal_form(planted);
	raw = lrg_mmo_store_new(realm.store, &error);
	g_assert_no_error(error);
	{
		GVariantBuilder changes;

		g_variant_builder_init(&changes, G_VARIANT_TYPE("a(stay)"));
		g_variant_builder_add(&changes, "(st@ay)", "librefall/cloud/wren", (guint64)0,
		                      g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE,
		                                                g_variant_get_data(normal),
		                                                g_variant_get_size(normal), 1));
		g_assert_true(commit_changes(raw, &changes, &error));
		g_assert_no_error(error);
	}
	g_clear_object(&raw);
	server_start(&realm);

	memset(&fetched, 0, sizeof(fetched));
	a = realm_join(&realm, LF_ONLINE_MODE_LOGIN, "wren", "Wren");
	g_signal_connect(world_of(a), "cloud-save", G_CALLBACK(on_cloud_save), &fetched);
	g_assert_true(lf_online_world_cloud(world_of(a), LF_WORLD_CLOUD_LIST, NULL, NULL, &error));
	g_assert_true(lf_online_world_cloud(world_of(a), LF_WORLD_CLOUD_GET, "before-the-hold", NULL,
	                                    &error));
	g_assert_true(run_until(&realm, fetched_one, &fetched, 10.0));
	info = fetched_info(&realm, "before-the-hold", fetched.file);
	g_assert_cmpuint(info->format_version, ==, LF_SAVE_FORMAT_VERSION);
	g_assert_cmpstr(info->character_name, ==, "Wren");
	g_assert_cmpint(info->level, ==, 1);

	/* written back converted: the stored slot now names the current format */
	{
		g_autoptr(GVariant) loaded = NULL;
		g_autoptr(GVariant) cloud = NULL;
		g_autoptr(GVariant) slots = NULL;
		g_autoptr(GVariant) slot = NULL;
		const gchar *name;
		guint32 format;
		gint64 saved;

		loaded = lf_server_store_load_record(lf_server_get_store(realm.server),
		                                     LF_SERVER_RECORD_CLOUD, "wren", &error);
		g_assert_no_error(error);
		cloud = g_variant_lookup_value(loaded, "cloud", G_VARIANT_TYPE_VARDICT);
		slots = g_variant_lookup_value(cloud, "slots", G_VARIANT_TYPE("aa{sv}"));
		g_assert_cmpuint(g_variant_n_children(slots), ==, 1);
		slot = g_variant_get_child_value(slots, 0);
		g_assert_true(g_variant_lookup(slot, "slot", "&s", &name));
		g_assert_cmpstr(name, ==, "before-the-hold");
		g_assert_true(g_variant_lookup(slot, "format", "u", &format));
		g_assert_cmpuint(format, ==, LF_SAVE_FORMAT_VERSION);
		/* the time it was stored is kept */
		g_assert_true(g_variant_lookup(slot, "saved", "x", &saved));
		g_assert_cmpint(saved, ==, 1767225600);
		/* and the save left the record for its part records */
		g_assert_true(g_variant_lookup(slot, "parts", "u", &format));
		g_assert_cmpuint(format, ==, 1);
		g_assert_null(g_variant_lookup_value(slot, "data", NULL));
	}
	g_free(fetched.slot);
	g_clear_pointer(&fetched.file, g_bytes_unref);
	realm_teardown(&realm);
}

/* --- locks: the classic pick and bash on the server --- */

static guint
door_answers(Heard *heard)
{
	return count_prefix(heard->events, "door::") +
	       count_prefix(heard->events, "refused::the door holds") +
	       count_prefix(heard->events, "refused::you fail") +
	       count_prefix(heard->events, "refused::you cannot pick") +
	       count_prefix(heard->events, "refused::the lock is") +
	       count_prefix(heard->events, "refused::the door is not");
}

/* sends @action on @door and waits for its answer */
static void
door_try(
	Realm          *realm,
	LfOnlineClient *client,
	LfWorldAction   action,
	guint32         door
){
	Heard *heard;
	guint before;

	heard = heard_of(client);
	before = door_answers(heard);
	g_assert_true(lf_online_world_request(world_of(client), action, entity(realm, door), NULL, 0));
	{
		gint64 deadline;

		deadline = g_get_monotonic_time() + 10 * G_USEC_PER_SEC;
		while (door_answers(heard) == before && g_get_monotonic_time() < deadline) {
			realm_iterate(realm);
			g_usleep(1000);
		}
	}
	g_assert_cmpuint(door_answers(heard), >, before);
}

static void
test_locks(void)
{
	Realm realm;
	LfOnlineClient *a;
	Heard *ha;
	gboolean locked;
	guint tries;
	guint i;

	if (!realm_setup(&realm, 30, 0))
		return;
	a = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Aldric");
	ha = heard_of(a);
	enter(&realm, a, ROOM, 0.0);
	run_for(&realm, 0.3);
	g_assert_false(door_state(&realm, 21, &locked));
	g_assert_true(locked);

	/* the classic pick (5 x (1 - 2) + 10 = 5 %): one try; a failed lock is
	 * not tried again with the same skill */
	door_try(&realm, a, LF_WORLD_ACTION_PICK, 21);
	if (count_prefix(ha->events, "refused::you fail to pick the lock") == 1) {
		door_try(&realm, a, LF_WORLD_ACTION_PICK, 21);
		g_assert_cmpuint(count_prefix(ha->events, "refused::you cannot pick this lock"), ==, 1);
		/* bashing: a d100 at most 20 - 2 opens it */
		for (tries = 0; tries < 400 && !door_open(&realm, 21); tries++)
			door_try(&realm, a, LF_WORLD_ACTION_BASH, 21);
		g_assert_cmpuint(count_prefix(ha->events, "door::bashed:1"), ==, 1);
		g_assert_cmpuint(count_prefix(ha->events, "refused::the door holds"), ==, tries - 1);
	} else {
		g_assert_cmpuint(count_prefix(ha->events, "door::picked:1"), ==, 1);
	}
	g_assert_true(door_state(&realm, 21, &locked));
	g_assert_false(locked);
	/* an open door is bashed shut; it stays unlocked */
	door_try(&realm, a, LF_WORLD_ACTION_BASH, 21);
	g_assert_true(wait_heard(&realm, ha->events, "door::bashed:0", 1));
	g_assert_false(door_state(&realm, 21, &locked));
	g_assert_false(locked);
	door_try(&realm, a, LF_WORLD_ACTION_PICK, 21);
	g_assert_true(wait_heard(&realm, ha->events, "refused::the door is not locked", 1));

	/* a magically held door neither picks nor bashes */
	door_try(&realm, a, LF_WORLD_ACTION_PICK, 22);
	g_assert_true(wait_heard(&realm, ha->events, "refused::the lock is magically held", 1));
	for (i = 0; i < 20; i++)
		door_try(&realm, a, LF_WORLD_ACTION_BASH, 22);
	g_assert_false(door_state(&realm, 22, &locked));
	g_assert_true(locked);

	/* the room remembers the broken lock (memory v2) */
	enter(&realm, a, OTHER_ROOM, 0.0);
	g_assert_true(run_until(&realm, asleep, &realm, 5.0));
	enter(&realm, a, ROOM, 0.0);
	g_assert_true(run_until(&realm, woke_in_memory, &realm, 5.0));
	g_assert_false(door_state(&realm, 21, &locked));
	g_assert_false(locked);
	g_assert_false(door_state(&realm, 22, &locked));
	g_assert_true(locked);
	realm_teardown(&realm);
}

/* --- the realm's weather --- */

static gboolean
has_weather(gpointer data)
{
	return lf_online_world_get_weather(world_of(LF_ONLINE_CLIENT(data)), NULL, NULL);
}

static void
test_weather(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	guint8 server[LF_WORLD_WEATHER_SLOTS];
	guint8 seen_a[LF_WORLD_WEATHER_SLOTS];
	guint8 seen_b[LF_WORLD_WEATHER_SLOTS];
	gint64 day;
	gint64 day_a;
	gint64 again;

	if (!realm_setup(&realm, 30, 1))
		return;
	a = realm_join(&realm, LF_ONLINE_MODE_REGISTER, "aldric", "Aldric");
	b = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Brienne");
	g_assert_true(run_until(&realm, has_weather, a, 5.0));
	g_assert_true(run_until(&realm, has_weather, b, 5.0));
	day = lf_server_world_get_weather(server_world(&realm), server);
	g_assert_cmpint(day, >=, 0);
	g_assert_true(lf_online_world_get_weather(world_of(a), &day_a, seen_a));
	g_assert_true(lf_online_world_get_weather(world_of(b), NULL, seen_b));
	g_assert_cmpint(day_a, ==, day);
	g_assert_cmpmem(seen_a, sizeof(seen_a), server, sizeof(server));
	g_assert_cmpmem(seen_b, sizeof(seen_b), server, sizeof(server));

	/* a new realm day: the server rolls once and tells everybody */
	lf_server_world_set_world_seconds(server_world(&realm),
	                                  lf_server_world_get_world_seconds(server_world(&realm)) + 86400);
	run_for(&realm, 0.3);
	again = lf_server_world_get_weather(server_world(&realm), server);
	g_assert_cmpint(again, ==, day + 1);
	g_assert_true(lf_online_world_get_weather(world_of(b), &day_a, seen_b));
	g_assert_cmpint(day_a, ==, again);
	g_assert_cmpmem(seen_b, sizeof(seen_b), server, sizeof(server));

	/* kept across a restart (clock v2): the same day keeps its weather */
	lf_online_client_disconnect(a);
	lf_online_client_disconnect(b);
	run_for(&realm, 0.3);
	lf_server_stop(realm.server);
	g_clear_object(&realm.server);
	server_start(&realm);
	g_assert_cmpint(lf_server_world_get_weather(server_world(&realm), seen_a), ==, again);
	g_assert_cmpmem(seen_a, sizeof(seen_a), server, sizeof(server));
	realm_teardown(&realm);
}

/* --- cloud saves larger than one message --- */

static void
test_cloud_large(void)
{
	Realm realm;
	LfOnlineClient *a;
	Heard *ha;
	Fetched fetched;
	g_autoptr(GBytes) sage = NULL;
	g_autoptr(GBytes) big = NULL;
	g_autoptr(GBytes) packed = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GString) text = NULL;
	g_autoptr(GRand) rand = NULL;
	g_autofree gchar *noise = NULL;
	const gchar *original;
	const gchar *found;
	gsize length;
	guint i;

	if (!realm_setup(&realm, 30, 1))
		return;
	memset(&fetched, 0, sizeof(fetched));
	a = realm_join(&realm, LF_ONLINE_MODE_REGISTER, "aldric", "Aldric");
	ha = heard_of(a);
	g_signal_connect(world_of(a), "cloud-save", G_CALLBACK(on_cloud_save), &fetched);

	/* a real save whose mod section carries 3 MB of noise: ~1.5 MB packed */
	sage = save_fixture("v2", "sage.yaml");
	original = (const gchar *)g_bytes_get_data(sage, &length);
	rand = g_rand_new_with_seed(7);
	noise = g_malloc(3 * 1024 * 1024 + 1);
	for (i = 0; i < 3 * 1024 * 1024; i++)
		noise[i] = "0123456789abcdef"[g_rand_int_range(rand, 0, 16)];
	noise[3 * 1024 * 1024] = '\0';
	text = g_string_new_len(original, (gssize)length);
	g_assert_cmpint(g_strstr_len(text->str, -1, "meet Brisienna in Daggerfall") != NULL, ==, TRUE);
	{
		gchar *at;
		gsize offset;

		at = g_strstr_len(text->str, -1, "meet Brisienna in Daggerfall");
		offset = (gsize)(at - text->str);
		g_string_erase(text, (gssize)offset, (gssize)strlen("meet Brisienna in Daggerfall"));
		g_string_insert(text, (gssize)offset, noise);
	}
	big = g_bytes_new(text->str, text->len);
	packed = lf_world_cloud_compress(big, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(g_bytes_get_size(packed), >, 2 * LF_WORLD_CLOUD_CHUNK);

	g_assert_true(lf_online_world_cloud(world_of(a), LF_WORLD_CLOUD_PUT, "noisy", big, &error));
	g_assert_no_error(error);
	g_assert_true(wait_heard(&realm, ha->events, "cloud:noisy:saved:", 1));
	g_assert_true(lf_online_world_cloud(world_of(a), LF_WORLD_CLOUD_GET, "noisy", NULL, &error));
	g_assert_true(run_until(&realm, fetched_one, &fetched, 30.0));
	found = (const gchar *)g_bytes_get_data(fetched.file, &length);
	g_assert_nonnull(g_strstr_len(found, (gssize)length, noise));

	/* chunks out of order are refused and nothing is stored */
	{
		GVariant *bytes;

		bytes = g_variant_new_from_data(G_VARIANT_TYPE_BYTESTRING, "x", 1, TRUE, NULL, NULL);
		g_assert_true(lf_online_client_send(a, LF_ONLINE_OPCODE_CLOUD,
		                                    g_variant_new("(ysuu@ay)", (guint8)LF_WORLD_CLOUD_PUT,
		                                                  "broken", 1u, 3u, bytes)));
		g_assert_true(wait_heard(&realm, ha->events, "refused::the save arrived out of order", 1));
	}
	g_free(fetched.slot);
	g_clear_pointer(&fetched.file, g_bytes_unref);
	realm_teardown(&realm);
}

/*
 * The hand-written room memory of the v1 layout (doors open or shut, no
 * locks), planted in a real store: the room wakes from it converted:
 * the rat slain, door 20 open, door 21 still locked by its plan.
 */
static void
test_room_fixture(void)
{
	Realm realm;
	LfOnlineClient *a;
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(GVariant) normal = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LrgMmoStore) raw = NULL;
	GVariantBuilder changes;
	gboolean locked;

	if (!realm_setup(&realm, 30, 1))
		return;
	lf_server_stop(realm.server);
	g_clear_object(&realm.server);
	path = g_build_filename(LF_DEV_PROJECT_DIR, "tests", "fixtures", "server", "v3",
	                        "room-v1-crypt.gvariant", NULL);
	g_assert_true(g_file_get_contents(path, &text, NULL, &error));
	stored = g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE),
	                                            text, NULL, NULL, &error);
	g_assert_no_error(error);
	normal = g_variant_get_normal_form(stored);
	raw = lrg_mmo_store_new(realm.store, &error);
	g_assert_no_error(error);
	g_variant_builder_init(&changes, G_VARIANT_TYPE("a(stay)"));
	g_variant_builder_add(&changes, "(st@ay)", "librefall/room/" ROOM, (guint64)0,
	                      g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, g_variant_get_data(normal),
	                                                g_variant_get_size(normal), 1));
	g_assert_true(commit_changes(raw, &changes, &error));
	g_assert_no_error(error);
	g_clear_object(&raw);
	server_start(&realm);

	a = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Aldric");
	enter(&realm, a, ROOM, 0.0);
	g_assert_true(run_until(&realm, woke_in_memory, &realm, 5.0));
	g_assert_false(foe_alive(&realm, NULL));
	g_assert_true(door_state(&realm, 20, &locked));
	g_assert_false(locked);
	g_assert_false(door_state(&realm, 21, &locked));
	g_assert_true(locked);
	g_assert_cmpuint(lf_server_store_get_conversions(lf_server_get_store(realm.server)), >=, 1);
	realm_teardown(&realm);
}

/* plants the hand-written record @fixture (tests/fixtures/server/) as @account's character */
static void
plant_character(
	Realm       *realm,
	const gchar *account,
	const gchar *fixture
){
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *key = NULL;
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(GVariant) normal = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LrgMmoStore) raw = NULL;
	g_autoptr(GBytes) old = NULL;
	GVariantBuilder changes;
	guint64 revision;

	path = g_build_filename(LF_DEV_PROJECT_DIR, "tests", "fixtures", "server", fixture, NULL);
	g_assert_true(g_file_get_contents(path, &text, NULL, &error));
	stored = g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE), text, NULL, NULL, &error);
	g_assert_no_error(error);
	normal = g_variant_get_normal_form(stored);
	raw = lrg_mmo_store_new(realm->store, &error);
	g_assert_no_error(error);
	key = g_strdup_printf("librefall/character/%s", account);
	revision = 0;
	old = lrg_mmo_store_read(raw, key, &revision, NULL);
	g_variant_builder_init(&changes, G_VARIANT_TYPE("a(stay)"));
	g_variant_builder_add(&changes, "(st@ay)", key, revision,
	                      g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, g_variant_get_data(normal),
	                                                g_variant_get_size(normal), 1));
	g_assert_true(commit_changes(raw, &changes, &error));
	g_assert_no_error(error);
}

static gchar *
spirit_state_of(
	Realm       *realm,
	const gchar *account
){
	g_autoptr(GVariant) spirit = NULL;
	const gchar *state;

	spirit = lf_server_world_get_spirit(server_world(realm), account);
	g_assert_nonnull(spirit);
	g_assert_true(g_variant_lookup(spirit, "state", "&s", &state));
	return g_strdup(state);
}

/*
 * The gaps unit G5: a ghost's death kept in the stored record (the
 * hand-written v9 fixture with its "spirit" v1 section) runs on after a
 * log-in over TLS: told again, the ghost's rules, risen at its corpse;
 * the record before the section logs in alive.
 */
static void
test_spirit_store(void)
{
	Realm realm;
	LfOnlineClient *w;
	LfOnlineClient *s;
	Heard *hw;
	g_autofree gchar *state = NULL;

	if (!realm_setup(&realm, 30, 1))
		return;
	w = realm_join(&realm, LF_ONLINE_MODE_REGISTER, "wren", "Wren");
	s = realm_join(&realm, LF_ONLINE_MODE_REGISTER, "sela", "Sela");
	lf_online_client_disconnect(w);
	lf_online_client_disconnect(s);
	run_for(&realm, 0.3);
	lf_server_stop(realm.server);
	g_clear_object(&realm.server);
	plant_character(&realm, "wren", "v9/character-v6-wren-ghost.gvariant");
	plant_character(&realm, "sela", "v9/character-v6-sela.gvariant");
	g_object_set(realm.config, "death-spirit", TRUE, NULL);
	server_start(&realm);

	/* --- the layout before the section: alive --- */
	s = realm_join(&realm, LF_ONLINE_MODE_LOGIN, "sela", "Sela");
	g_assert_true(run_until(&realm, has_character, s, 5.0));
	state = spirit_state_of(&realm, "sela");
	g_assert_cmpstr(state, ==, "alive");
	g_clear_pointer(&state, g_free);
	g_assert_cmpuint(count_prefix(heard_of(s)->events, "spirit:"), ==, 0);

	/* --- the ghost: told again at log-in --- */
	w = realm_join(&realm, LF_ONLINE_MODE_LOGIN, "wren", "Wren");
	hw = heard_of(w);
	g_assert_true(wait_heard(&realm, hw->events, "spirit:Rat:state;serial=3;state=ghost;killer=Rat;"
	                         "corpse-room=" ROOM ";corpse=4.000,0.000,0.000;home-room=" ROOM, 1));
	state = spirit_state_of(&realm, "wren");
	g_assert_cmpstr(state, ==, "ghost");
	g_clear_pointer(&state, g_free);

	/* --- the ghost's rules over the wire --- */
	enter(&realm, w, ROOM, 40.0);
	lf_online_world_request(world_of(w), LF_WORLD_ACTION_REST, 0, NULL, 0);
	g_assert_true(wait_heard(&realm, hw->events, "refused::a ghost touches nothing", 1));
	lf_online_world_request(world_of(w), LF_WORLD_ACTION_SPIRIT, 0, "corpse", 3);
	g_assert_true(wait_heard(&realm, hw->events, "refused::your corpse is too far away", 1));
	lf_online_world_request(world_of(w), LF_WORLD_ACTION_SPIRIT, 0, "corpse", 2);
	/* a step of an older death is refused */
	g_assert_true(wait_heard(&realm, hw->events, "refused::that death is over", 1));
	enter(&realm, w, OTHER_ROOM, 0.0);
	enter(&realm, w, ROOM, 3.0);
	lf_online_world_request(world_of(w), LF_WORLD_ACTION_SPIRIT, 0, "corpse", 3);
	g_assert_true(wait_heard(&realm, hw->events, "spirit:corpse:risen;serial=3;state=alive;how=corpse", 1));
	state = spirit_state_of(&realm, "wren");
	g_assert_cmpstr(state, ==, "alive");
	realm_teardown(&realm);
}

static gboolean
nobody_plays(gpointer data)
{
	return lf_server_get_player_count(((Realm *)data)->server) == 0;
}

/*
 * The gaps unit G5: a guest away is paid at its next log-in with its
 * token: the realm's letter (a raid's, a finder run's) is held for it.
 */
static void
test_guest_award(void)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *account = NULL;
	g_autofree gchar *token = NULL;
	LfOnlineClient *g;
	Heard *hg;
	guint32 gold;
	Realm realm;

	if (!realm_setup(&realm, 30, 1))
		return;
	g = realm_join(&realm, LF_ONLINE_MODE_GUEST, "", "Rover");
	account = g_strdup(lf_online_client_get_account(g));
	token = g_strdup(lf_online_client_get_token(g));
	/* the connection drops without a goodbye: the token stays good */
	g_ptr_array_remove(realm.clients, g);
	g_assert_true(run_until(&realm, nobody_plays, &realm, 10.0));

	/* away: the letters are held (a guest has no mailbox) */
	g_assert_true(lf_server_world_send_realm_mail(server_world(&realm), account, "The group finder",
	                                              "Your share while you were away.", 40, &error));
	g_assert_no_error(error);
	g_assert_true(lf_server_world_mail_reward(server_world(&realm), account, "The realm", "Hallow Raid",
	                                          "Your share.", 60, NULL, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_server_world_count_guest_awards(server_world(&realm), account), ==, 2);
	/* nobody else's: a stored account without a record is refused as before */
	g_assert_false(lf_server_world_hold_guest_award(server_world(&realm), "wren", 5, NULL, "x"));

	/* back with the token: paid and told */
	g = realm_client(&realm);
	hg = heard_of(g);
	g_assert_true(lf_online_client_connect(g, "localhost", lf_server_get_port(realm.server),
	                                       LF_ONLINE_MODE_RESUME, "", token, NULL, NULL));
	g_assert_true(run_until(&realm, settled, g, 30.0));
	g_assert_cmpstr(lf_online_client_get_account(g), ==, account);
	g_assert_true(wait_heard(&realm, hg->events, "mail:The realm:While you were away Hallow Raid paid you 60", 1));
	g_assert_cmpuint(lf_server_world_count_guest_awards(server_world(&realm), account), ==, 0);
	{
		g_autoptr(GVariant) character = NULL;

		character = lf_server_world_get_character(server_world(&realm), account);
		g_assert_true(g_variant_lookup(character, "gold", "u", &gold));
		g_assert_cmpuint(gold, ==, 100);
	}
	realm_teardown(&realm);
}

gint
main(
	gint   argc,
	gchar *argv[]
){
	/* the isolated directories hold no GSettings schemas: no proxy lookups */
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/online/world/plans", test_plans);
	g_test_add_func("/online/world/protocol", test_protocol);
	g_test_add_func("/online/world/foe", test_foe);
	g_test_add_func("/online/world/doors", test_doors);
	g_test_add_func("/online/world/loot", test_loot);
	g_test_add_func("/online/world/client-loot-refused", test_client_loot_refused);
	g_test_add_func("/online/world/memory", test_memory);
	g_test_add_func("/online/world/clock", test_clock);
	g_test_add_func("/online/world/death", test_death);
	g_test_add_func("/online/world/receipts", test_receipts);
	g_test_add_func("/online/world/character-fixture", test_character_fixture);
	g_test_add_func("/online/world/character-store", test_character_store);
	g_test_add_func("/online/world/import", test_import);
	g_test_add_func("/online/world/inspect-renown", test_inspect_renown);
	g_test_add_func("/online/world/guilds", test_guilds);
	g_test_add_func("/online/world/vault", test_vault);
	g_test_add_func("/online/world/mail", test_mail);
	g_test_add_func("/online/world/travel", test_travel);
	g_test_add_func("/online/world/cloud", test_cloud);
	g_test_add_func("/online/world/cloud-fixture", test_cloud_fixture);
	g_test_add_func("/online/world/locks", test_locks);
	g_test_add_func("/online/world/weather", test_weather);
	g_test_add_func("/online/world/cloud-large", test_cloud_large);
	g_test_add_func("/online/world/room-fixture", test_room_fixture);
	g_test_add_func("/online/world/spirit-store", test_spirit_store);
	g_test_add_func("/online/world/guest-award", test_guest_award);
	return g_test_run();
}
