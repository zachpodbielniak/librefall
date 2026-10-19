/*
 * test-online-protocol.c - the online wire protocol: encoding, decoding,
 *                          validation of hostile input, room keys, names
 *                          and the version notice (M16, U16.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: no sockets.  Hostile frames are built with libregnum's LRGM
 * encoder directly so they get past the framing and test the payload
 * checks.
 */

#include <librefall.h>
#include <libregnum.h>

#include <math.h>
#include <string.h>

/* a frame with any opcode and payload bytes, past lf_online_encode()'s checks */
static GBytes *
raw_frame(
	guint         opcode,
	guint64       sequence,
	gconstpointer data,
	gsize         size
){
	g_autoptr(GBytes) payload = NULL;
	g_autoptr(GError) error = NULL;
	GBytes *frame;

	payload = g_bytes_new(data, size);
	frame = lrg_mmo_protocol_encode(opcode, sequence, payload, FALSE, &error);
	g_assert_no_error(error);
	return frame;
}

/* a frame of @value's bytes under @opcode, whatever its type */
static GBytes *
variant_frame(
	guint     opcode,
	GVariant *value
){
	g_autoptr(GVariant) owned = NULL;

	owned = g_variant_ref_sink(value);
	return raw_frame(opcode, 7, g_variant_get_data(owned), g_variant_get_size(owned));
}

static void
assert_rejected(
	GBytes   *frame,
	gboolean  from_client
){
	g_autoptr(GVariant) payload = NULL;
	g_autoptr(GError) error = NULL;

	payload = lf_online_decode(frame, from_client, NULL, NULL, &error);
	g_assert_null(payload);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

static GVariant *
hello(
	const gchar *version,
	guint8       mode,
	const gchar *account,
	const gchar *secret
){
	return g_variant_new("(usyssss)", (guint32)LF_ONLINE_PROTOCOL_VERSION, version, mode,
	                     account, secret, "", "");
}

/* every opcode survives a round trip with its fields */
static void
test_round_trip(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) frame = NULL;
	g_autoptr(GVariant) back = NULL;
	g_autoptr(GBytes) state = NULL;
	GVariantBuilder updates;
	GVariant *page;
	guint opcode;
	guint64 sequence;
	const gchar *account;
	gdouble dx;

	/* hello, as the client sends it */
	frame = lf_online_encode(LF_ONLINE_OPCODE_HELLO, 1,
	                         hello(LF_VERSION_STRING, LF_ONLINE_MODE_LOGIN, "wren", "a long password"),
	                         &error);
	g_assert_no_error(error);
	back = lf_online_decode(frame, TRUE, &opcode, &sequence, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(opcode, ==, LF_ONLINE_OPCODE_HELLO);
	g_assert_cmpuint(sequence, ==, 1);
	g_variant_get_child(back, 3, "&s", &account);
	g_assert_cmpstr(account, ==, "wren");
	g_clear_pointer(&back, g_variant_unref);
	g_clear_pointer(&frame, g_bytes_unref);

	/* the same frame is not accepted in the other direction */
	frame = lf_online_encode(LF_ONLINE_OPCODE_INPUT, 2,
	                         g_variant_new("(tdddd)", (guint64)5, 1.5, 0.0, -2.0, 90.0), &error);
	g_assert_no_error(error);
	assert_rejected(frame, FALSE);
	back = lf_online_decode(frame, TRUE, &opcode, NULL, &error);
	g_assert_no_error(error);
	g_variant_get_child(back, 1, "d", &dx);
	g_assert_cmpfloat(dx, ==, 1.5);
	g_clear_pointer(&back, g_variant_unref);
	g_clear_pointer(&frame, g_bytes_unref);

	/* a state with a replication page (compressed on the wire) */
	state = lf_online_entity_state_new(LF_ONLINE_ENTITY_DOOR, "gate", 45.0, 1);
	g_variant_builder_init(&updates, G_VARIANT_TYPE("a(ttddday)"));
	g_variant_builder_add(&updates, "(ttddd@ay)", (guint64)9, (guint64)1, 1.0, 2.0, 3.0,
	                      g_variant_new_from_bytes(G_VARIANT_TYPE_BYTESTRING, state, TRUE));
	page = g_variant_new("(t@a(ttddday)@at)", (guint64)3, g_variant_builder_end(&updates),
	                     g_variant_new_array(G_VARIANT_TYPE_UINT64, NULL, 0));
	frame = lf_online_encode(LF_ONLINE_OPCODE_STATE, 3,
	                         g_variant_new("(tddds@m(ta(ttddday)at))", (guint64)4, 1.0, 2.0, 3.0,
	                                       "exterior:100,200",
	                                       g_variant_new_maybe(NULL, page)), &error);
	g_assert_no_error(error);
	back = lf_online_decode(frame, FALSE, &opcode, NULL, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(opcode, ==, LF_ONLINE_OPCODE_STATE);
	g_clear_pointer(&back, g_variant_unref);
	g_clear_pointer(&frame, g_bytes_unref);

	/* the encoder refuses what the decoder would */
	frame = lf_online_encode(LF_ONLINE_OPCODE_ENTER, 4,
	                         g_variant_new("(tsdddd)", (guint64)1, "exterior:2000,1", 0.0, 0.0,
	                                       0.0, 0.0), &error);
	g_assert_null(frame);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	frame = lf_online_encode(LF_ONLINE_OPCODE_ACK, 0, g_variant_new("(t)", (guint64)1), &error);
	g_assert_null(frame);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

/* malformed and hostile frames are refused, never half-read */
static void
test_malformed(void)
{
	g_autoptr(GBytes) good = NULL;
	g_autoptr(GBytes) frame = NULL;
	g_autoptr(GError) error = NULL;
	gsize size;
	const guint8 *data;
	guint8 junk[16];
	guint8 *big;

	/* garbage, truncation, a trailing byte */
	memset(junk, 0xa5, sizeof(junk));
	frame = g_bytes_new(junk, sizeof(junk));
	assert_rejected(frame, TRUE);
	g_clear_pointer(&frame, g_bytes_unref);

	good = lf_online_encode(LF_ONLINE_OPCODE_PING, 1, g_variant_new("(x)", (gint64)42), &error);
	g_assert_no_error(error);
	data = (const guint8 *)g_bytes_get_data(good, &size);
	frame = g_bytes_new(data, size - 1);
	assert_rejected(frame, TRUE);
	g_clear_pointer(&frame, g_bytes_unref);
	big = g_malloc(size + 1);
	memcpy(big, data, size);
	big[size] = 0;
	frame = g_bytes_new_take(big, size + 1);
	assert_rejected(frame, TRUE);
	g_clear_pointer(&frame, g_bytes_unref);

	/* an unknown opcode, a zero sequence */
	frame = raw_frame(200, 1, "", 0);
	assert_rejected(frame, TRUE);
	g_clear_pointer(&frame, g_bytes_unref);

	/* the right opcode with the wrong type: a string where a tuple belongs */
	frame = variant_frame(LF_ONLINE_OPCODE_INPUT, g_variant_new_string("move me"));
	assert_rejected(frame, TRUE);
	g_clear_pointer(&frame, g_bytes_unref);

	/* over the opcode's limit: a 64-byte input */
	big = g_malloc0(100);
	frame = raw_frame(LF_ONLINE_OPCODE_INPUT, 1, big, 100);
	g_free(big);
	assert_rejected(frame, TRUE);
	g_clear_pointer(&frame, g_bytes_unref);

	/* not finite, out of range */
	frame = variant_frame(LF_ONLINE_OPCODE_INPUT,
	                      g_variant_new("(tdddd)", (guint64)1, NAN, 0.0, 0.0, 0.0));
	assert_rejected(frame, TRUE);
	g_clear_pointer(&frame, g_bytes_unref);
	frame = variant_frame(LF_ONLINE_OPCODE_INPUT,
	                      g_variant_new("(tdddd)", (guint64)1, 1.0e12, 0.0, 0.0, 0.0));
	assert_rejected(frame, TRUE);
	g_clear_pointer(&frame, g_bytes_unref);
	frame = variant_frame(LF_ONLINE_OPCODE_INPUT,
	                      g_variant_new("(tdddd)", (guint64)0, 1.0, 0.0, 0.0, 0.0));
	assert_rejected(frame, TRUE);
	g_clear_pointer(&frame, g_bytes_unref);

	/* identity fields: a bad mode, a hostile account id, a huge secret */
	frame = variant_frame(LF_ONLINE_OPCODE_HELLO, hello(LF_VERSION_STRING, 9, "wren", "x"));
	assert_rejected(frame, TRUE);
	g_clear_pointer(&frame, g_bytes_unref);
	frame = variant_frame(LF_ONLINE_OPCODE_HELLO,
	                      hello(LF_VERSION_STRING, LF_ONLINE_MODE_LOGIN, "wren'; drop", "x"));
	assert_rejected(frame, TRUE);
	g_clear_pointer(&frame, g_bytes_unref);
	{
		g_autofree gchar *secret = g_strnfill(LF_ONLINE_MAX_SECRET + 1, 'k');

		frame = variant_frame(LF_ONLINE_OPCODE_HELLO,
		                      hello(LF_VERSION_STRING, LF_ONLINE_MODE_LOGIN, "wren", secret));
		assert_rejected(frame, TRUE);
		g_clear_pointer(&frame, g_bytes_unref);
	}

	/* a room key outside the map */
	frame = variant_frame(LF_ONLINE_OPCODE_ENTER,
	                      g_variant_new("(tsdddd)", (guint64)1, "dungeon:5,999", 0.0, 0.0, 0.0, 0.0));
	assert_rejected(frame, TRUE);
	g_clear_pointer(&frame, g_bytes_unref);

	/* a refusal reason that does not exist */
	frame = variant_frame(LF_ONLINE_OPCODE_REFUSE,
	                      g_variant_new("(ussu)", (guint32)999, "no", "0.10.0", (guint32)1));
	assert_rejected(frame, FALSE);
}

static void
test_room_keys(void)
{
	LfOnlineSpaceKind kind;
	gint x;
	gint y;

	g_assert_true(lf_online_room_key_parse("exterior:100,200", &kind, &x, &y));
	g_assert_cmpint(kind, ==, LF_ONLINE_SPACE_EXTERIOR);
	g_assert_cmpint(x, ==, 100);
	g_assert_cmpint(y, ==, 200);
	g_assert_true(lf_online_room_key_parse("dungeon:0,499", &kind, &x, &y));
	g_assert_cmpint(kind, ==, LF_ONLINE_SPACE_DUNGEON);
	g_assert_true(lf_online_room_key_parse("interior:101,200:3,4:12", &kind, &x, &y));
	g_assert_cmpint(kind, ==, LF_ONLINE_SPACE_INTERIOR);
	g_assert_cmpint(x, ==, 101);
	g_assert_true(lf_online_room_key_parse("interior:custom:my.house-1", &kind, NULL, NULL));
	g_assert_cmpint(kind, ==, LF_ONLINE_SPACE_INTERIOR);

	g_assert_false(lf_online_room_key_parse(NULL, NULL, NULL, NULL));
	g_assert_false(lf_online_room_key_parse("", NULL, NULL, NULL));
	g_assert_false(lf_online_room_key_parse("exterior", NULL, NULL, NULL));
	g_assert_false(lf_online_room_key_parse("exterior:1000,0", NULL, NULL, NULL));
	g_assert_false(lf_online_room_key_parse("exterior:0,500", NULL, NULL, NULL));
	g_assert_false(lf_online_room_key_parse("exterior:-1,0", NULL, NULL, NULL));
	g_assert_false(lf_online_room_key_parse("exterior:01,2", NULL, NULL, NULL));
	g_assert_false(lf_online_room_key_parse("exterior:1,2 ", NULL, NULL, NULL));
	/* M19: a dungeon may end in an instance tag of 1 .. 48 letters,
	 * digits, '-', '_' or '.' (U19.1's finder instances, U19.3's planes,
	 * U19.4's wings) */
	g_assert_true(lf_online_room_key_parse("dungeon:1,2:3", NULL, NULL, NULL));
	g_assert_true(lf_online_room_key_parse("dungeon:1,2:a_b", NULL, NULL, NULL));
	g_assert_true(lf_online_room_key_parse("dungeon:1,2:a.b", NULL, NULL, NULL));
	g_assert_true(lf_online_room_key_parse("dungeon:5,6:plane-3", &kind, &x, &y));
	g_assert_cmpint(kind, ==, LF_ONLINE_SPACE_DUNGEON);
	g_assert_cmpint(x, ==, 5);
	g_assert_cmpint(y, ==, 6);
	g_assert_false(lf_online_room_key_parse("dungeon:1,2:", NULL, NULL, NULL));
	g_assert_false(lf_online_room_key_parse("dungeon:1,2:a:b", NULL, NULL, NULL));
	g_assert_false(lf_online_room_key_parse("dungeon:1,2:a b", NULL, NULL, NULL));
	g_assert_true(lf_online_room_key_parse("dungeon:1,2:abcdefghijabcdefghijabcdefghijabcdefghijabcdefgh",
	                                       NULL, NULL, NULL));
	g_assert_false(lf_online_room_key_parse("dungeon:1,2:abcdefghijabcdefghijabcdefghijabcdefghijabcdefghi",
	                                        NULL, NULL, NULL));
	g_assert_false(lf_online_room_key_parse("dungeon:1,2;x", NULL, NULL, NULL));
	g_assert_true(lf_online_room_key_parse("dungeon:100,200:sd-3-1", NULL, NULL, NULL));
	g_assert_true(lf_online_room_key_parse("dungeon:100,200:plane-1.a_b", NULL, NULL, NULL));
	g_assert_false(lf_online_room_key_parse("dungeon:1,2:a/b", NULL, NULL, NULL));
	g_assert_false(lf_online_room_key_parse("interior:1,2:3,4", NULL, NULL, NULL));
	g_assert_false(lf_online_room_key_parse("interior:1,2:3,4:1024", NULL, NULL, NULL));
	g_assert_false(lf_online_room_key_parse("interior:custom:", NULL, NULL, NULL));
	g_assert_false(lf_online_room_key_parse("interior:custom:a b", NULL, NULL, NULL));
	g_assert_false(lf_online_room_key_parse("heaven:1,1", NULL, NULL, NULL));
}

static void
test_names(void)
{
	g_assert_true(lf_online_account_is_valid("wren"));
	g_assert_true(lf_online_account_is_valid("Wren_the-2nd"));
	g_assert_false(lf_online_account_is_valid(""));
	g_assert_false(lf_online_account_is_valid("wren lee"));
	g_assert_false(lf_online_account_is_valid("wr\xc3\xa9n"));
	{
		g_autofree gchar *long_id = g_strnfill(LF_ONLINE_MAX_ACCOUNT + 1, 'a');

		g_assert_false(lf_online_account_is_valid(long_id));
	}

	g_assert_true(lf_online_display_name_is_valid("Wren"));
	g_assert_true(lf_online_display_name_is_valid("Wren of Daggerfall"));
	g_assert_true(lf_online_display_name_is_valid("Ka'Ren-Dro"));
	g_assert_true(lf_online_display_name_is_valid("\xc3\x89lise"));
	g_assert_false(lf_online_display_name_is_valid("Wr"));
	g_assert_false(lf_online_display_name_is_valid(" Wren"));
	g_assert_false(lf_online_display_name_is_valid("Wren "));
	g_assert_false(lf_online_display_name_is_valid("Wren  Lee"));
	g_assert_false(lf_online_display_name_is_valid("1Wren"));
	g_assert_false(lf_online_display_name_is_valid("Wren<b>"));
	g_assert_false(lf_online_display_name_is_valid("\xff\xfe\xfd"));
}

static void
test_versions(void)
{
	g_autofree gchar *newer = NULL;
	g_autofree gchar *older = NULL;

	g_assert_true(lf_online_versions_compatible("0.10.0", "0.10.3"));
	g_assert_true(lf_online_versions_compatible("1.2.3", "1.2.3-dev"));
	g_assert_false(lf_online_versions_compatible("0.10.0", "0.11.0"));
	g_assert_false(lf_online_versions_compatible("1.10.0", "0.10.0"));
	g_assert_false(lf_online_versions_compatible("0.10", "0.10.0"));
	g_assert_false(lf_online_versions_compatible("zero.10.0", "0.10.0"));
	g_assert_false(lf_online_versions_compatible(NULL, "0.10.0"));
	g_assert_true(lf_online_versions_compatible(LF_VERSION_STRING, LF_VERSION_STRING));

	/* the notice names both versions and who updates */
	newer = lf_online_version_notice("0.9.0", 1, "0.10.2", 1);
	g_assert_nonnull(strstr(newer, "0.10.2"));
	g_assert_nonnull(strstr(newer, "0.9.0"));
	g_assert_nonnull(strstr(newer, "update librefall"));
	older = lf_online_version_notice("0.11.0", 1, "0.10.2", 1);
	g_assert_nonnull(strstr(older, "ask its administrator"));
}

static void
test_entity_state(void)
{
	g_autoptr(GBytes) state = NULL;
	g_autoptr(GBytes) junk = NULL;
	g_autofree gchar *name = NULL;
	LfOnlineEntityKind kind;
	gdouble yaw;
	guint32 flags;

	state = lf_online_entity_state_new(LF_ONLINE_ENTITY_LOOT, "corpse", 12.5, 3);
	g_assert_true(lf_online_entity_state_parse(state, &kind, &name, &yaw, &flags));
	g_assert_cmpint(kind, ==, LF_ONLINE_ENTITY_LOOT);
	g_assert_cmpstr(name, ==, "corpse");
	g_assert_cmpfloat(yaw, ==, 12.5);
	g_assert_cmpuint(flags, ==, 3);

	junk = g_bytes_new("\x01\x02\x03", 3);
	g_assert_false(lf_online_entity_state_parse(junk, NULL, NULL, NULL, NULL));
	g_assert_false(lf_online_entity_state_parse(NULL, NULL, NULL, NULL, NULL));
}

/* the opcode table: directions, signatures and limits */
static void
test_opcodes(void)
{
	GEnumClass *klass;
	guint i;

	klass = (GEnumClass *)g_type_class_ref(LF_TYPE_ONLINE_OPCODE);
	for (i = 0; i < klass->n_values; i++) {
		guint opcode;

		opcode = (guint)klass->values[i].value;
		g_assert_nonnull(lf_online_opcode_get_signature(opcode));
		g_assert_cmpuint(lf_online_opcode_get_limit(opcode), >, 0);
		g_assert_true(g_variant_type_string_is_valid(lf_online_opcode_get_signature(opcode)));
		g_assert_cmpint(lf_online_opcode_is_from_client(opcode), ==, opcode < 64);
	}
	g_type_class_unref(klass);
	g_assert_null(lf_online_opcode_get_signature(63));
	g_assert_cmpuint(lf_online_opcode_get_limit(63), ==, 0);
}

/* tab targeting: the target by the realm's id */
static void
test_unit_target(void)
{
	static const struct {
		guint8   kind;
		guint64  id;
		gboolean ok;
	} cases[] = {
		{ LF_ONLINE_UNIT_TARGET_NONE, 0, TRUE },
		{ LF_ONLINE_UNIT_TARGET_FOE, 42, TRUE },
		{ LF_ONLINE_UNIT_TARGET_PLAYER, 7, TRUE },
		{ LF_ONLINE_UNIT_TARGET_NONE, 5, FALSE },     /* an id without a kind */
		{ LF_ONLINE_UNIT_TARGET_FOE, 0, FALSE },      /* a kind without an id */
		{ 9, 3, FALSE }                               /* an unknown kind */
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(cases); i++) {
		g_autoptr(GVariant) client = NULL;
		g_autoptr(GVariant) server = NULL;

		client = g_variant_ref_sink(g_variant_new("(yt)", cases[i].kind, cases[i].id));
		server = g_variant_ref_sink(g_variant_new("(tyt)", G_GUINT64_CONSTANT(11), cases[i].kind, cases[i].id));
		g_assert_cmpint(lf_online_validate(LF_ONLINE_OPCODE_TARGET_UNIT, client, NULL), ==, cases[i].ok);
		g_assert_cmpint(lf_online_validate(LF_ONLINE_OPCODE_UNIT_TARGET, server, NULL), ==, cases[i].ok);
	}
	/* the relayed one names a body */
	{
		g_autoptr(GVariant) nobody = NULL;

		nobody = g_variant_ref_sink(g_variant_new("(tyt)", G_GUINT64_CONSTANT(0),
		                                          (guint8)LF_ONLINE_UNIT_TARGET_FOE, G_GUINT64_CONSTANT(4)));
		g_assert_false(lf_online_validate(LF_ONLINE_OPCODE_UNIT_TARGET, nobody, NULL));
	}
	g_assert_true(lf_online_opcode_is_from_client(LF_ONLINE_OPCODE_TARGET_UNIT));
	g_assert_false(lf_online_opcode_is_from_client(LF_ONLINE_OPCODE_UNIT_TARGET));
}

int
main(
	int   argc,
	char *argv[]
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/online/protocol/round-trip", test_round_trip);
	g_test_add_func("/online/protocol/malformed", test_malformed);
	g_test_add_func("/online/protocol/room-keys", test_room_keys);
	g_test_add_func("/online/protocol/names", test_names);
	g_test_add_func("/online/protocol/versions", test_versions);
	g_test_add_func("/online/protocol/entity-state", test_entity_state);
	g_test_add_func("/online/protocol/opcodes", test_opcodes);
	g_test_add_func("/online/protocol/unit-target", test_unit_target);

	return g_test_run();
}
