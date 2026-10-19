/*
 * test-hook-bus.c - LfHookBus / LfHookEvent tests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <librefall.h>

/* records the order handlers ran in */
typedef struct {
	GString *log;
} Fixture;

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	f->log = g_string_new(NULL);
}

static void
fixture_teardown(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	g_string_free(f->log, TRUE);
}

typedef struct {
	GString     *log;
	const gchar *tag;
	gboolean     consume;
	gint         vote;
} Recorder;

static gboolean
record_handler(
	LfHookEvent *event,
	gpointer     user_data
){
	Recorder *r;

	r = (Recorder *)user_data;
	g_string_append(r->log, r->tag);
	if (r->vote >= 0)
		lf_hook_event_vote(event, (LfHookDecision)r->vote);
	return r->consume;
}

static Recorder *
recorder(
	Fixture     *f,
	const gchar *tag
){
	Recorder *r;

	r = g_new0(Recorder, 1);
	r->log = f->log;
	r->tag = tag;
	r->vote = -1;
	return r;
}

static void
test_priority_order(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfHookBus) bus = NULL;

	(void)data;
	bus = lf_hook_bus_new();

	/* connection order deliberately differs from priority order;
	 * equal priorities keep connection order */
	lf_hook_bus_connect(bus, LF_HOOK_STARTUP, record_handler, recorder(f, "c"), g_free, 10);
	lf_hook_bus_connect(bus, LF_HOOK_STARTUP, record_handler, recorder(f, "a"), g_free, -10);
	lf_hook_bus_connect(bus, LF_HOOK_STARTUP, record_handler, recorder(f, "b1"), g_free, 0);
	lf_hook_bus_connect(bus, LF_HOOK_STARTUP, record_handler, recorder(f, "b2"), g_free, 0);
	lf_hook_bus_connect(bus, LF_HOOK_STARTUP, record_handler, recorder(f, "z"), g_free, G_MAXINT);
	lf_hook_bus_connect(bus, LF_HOOK_STARTUP, record_handler, recorder(f, "0"), g_free, G_MININT);

	g_assert_true(lf_hook_bus_emit_simple(bus, LF_HOOK_STARTUP));
	g_assert_cmpstr(f->log->str, ==, "0ab1b2cz");
	g_assert_cmpuint(lf_hook_bus_get_handler_count(bus, LF_HOOK_STARTUP), ==, 6);
}

static void
test_consumable(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfHookBus) bus = NULL;
	Recorder *eater;

	(void)data;
	bus = lf_hook_bus_new();

	lf_hook_bus_connect(bus, LF_HOOK_INPUT_ACTION, record_handler, recorder(f, "1"), g_free, 0);
	eater = recorder(f, "2");
	eater->consume = TRUE;
	lf_hook_bus_connect(bus, LF_HOOK_INPUT_ACTION, record_handler, eater, g_free, 1);
	lf_hook_bus_connect(bus, LF_HOOK_INPUT_ACTION, record_handler, recorder(f, "3"), g_free, 2);

	g_assert_true(lf_hook_bus_emit_simple(bus, LF_HOOK_INPUT_ACTION));
	g_assert_cmpstr(f->log->str, ==, "12");

	/* broadcast hooks ignore the return value */
	g_string_truncate(f->log, 0);
	eater = recorder(f, "x");
	eater->consume = TRUE;
	lf_hook_bus_connect(bus, LF_HOOK_PRE_UPDATE, record_handler, eater, g_free, 0);
	lf_hook_bus_connect(bus, LF_HOOK_PRE_UPDATE, record_handler, recorder(f, "y"), g_free, 1);
	g_assert_true(lf_hook_bus_emit_simple(bus, LF_HOOK_PRE_UPDATE));
	g_assert_cmpstr(f->log->str, ==, "xy");
}

static void
test_consumable_unhandled(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfHookBus) bus = NULL;

	(void)data;
	bus = lf_hook_bus_new();

	/* no handler and a non-consuming handler both report "not handled" */
	g_assert_false(lf_hook_bus_emit_simple(bus, LF_HOOK_INPUT_ACTION));
	lf_hook_bus_connect(bus, LF_HOOK_INPUT_ACTION, record_handler, recorder(f, "1"), g_free, 0);
	g_assert_false(lf_hook_bus_emit_simple(bus, LF_HOOK_INPUT_ACTION));
}

static void
test_decision(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfHookBus) bus = NULL;
	g_autoptr(LfHookEvent) event = NULL;
	Recorder *r;
	guint deny_id;

	(void)data;
	bus = lf_hook_bus_new();

	/* nobody voting: no opinion, allowed */
	event = lf_hook_event_new(LF_HOOK_TRAVEL_REQUEST);
	g_assert_true(lf_hook_bus_emit(bus, event));
	g_assert_cmpint(lf_hook_event_get_decision(event), ==, LF_HOOK_DECISION_NO_OPINION);

	r = recorder(f, "a");
	r->vote = LF_HOOK_DECISION_ALLOW;
	lf_hook_bus_connect(bus, LF_HOOK_TRAVEL_REQUEST, record_handler, r, g_free, 0);
	r = recorder(f, "s");
	lf_hook_bus_connect(bus, LF_HOOK_TRAVEL_REQUEST, record_handler, r, g_free, 0);

	g_assert_true(lf_hook_bus_emit(bus, event));
	g_assert_cmpint(lf_hook_event_get_decision(event), ==, LF_HOOK_DECISION_ALLOW);

	/* a single deny wins over any number of allows, whatever its order */
	r = recorder(f, "d");
	r->vote = LF_HOOK_DECISION_DENY;
	deny_id = lf_hook_bus_connect(bus, LF_HOOK_TRAVEL_REQUEST, record_handler, r, g_free, -5);
	g_assert_false(lf_hook_bus_emit(bus, event));
	g_assert_cmpint(lf_hook_event_get_decision(event), ==, LF_HOOK_DECISION_DENY);

	g_assert_true(lf_hook_bus_disconnect(bus, deny_id));
	g_assert_true(lf_hook_bus_emit(bus, event));
	g_assert_cmpint(lf_hook_event_get_decision(event), ==, LF_HOOK_DECISION_ALLOW);
}

static gboolean
replace_subject(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autoptr(GObject) replacement = NULL;
	gint64 generation;

	(void)user_data;

	/* each transform sees the previous handler's result */
	generation = lf_hook_event_get_int(event, "generation", 0);
	replacement = (GObject *)g_object_new(G_TYPE_OBJECT, NULL);
	g_object_set_data(replacement, "generation", GINT_TO_POINTER((gint)generation + 1));
	lf_hook_event_set_subject(event, replacement);
	lf_hook_event_set_int(event, "generation", generation + 1);
	return FALSE;
}

static void
test_transform(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfHookBus) bus = NULL;
	g_autoptr(LfHookEvent) event = NULL;
	g_autoptr(GObject) original = NULL;
	GObject *result;

	(void)f;
	(void)data;
	bus = lf_hook_bus_new();
	lf_hook_bus_connect(bus, LF_HOOK_ASSET_TEXTURE, replace_subject, NULL, NULL, 0);
	lf_hook_bus_connect(bus, LF_HOOK_ASSET_TEXTURE, replace_subject, NULL, NULL, 1);

	original = (GObject *)g_object_new(G_TYPE_OBJECT, NULL);
	event = lf_hook_event_new(LF_HOOK_ASSET_TEXTURE);
	lf_hook_event_set_subject(event, original);

	g_assert_true(lf_hook_bus_emit(bus, event));
	result = (GObject *)lf_hook_event_get_subject(event);
	g_assert_nonnull(result);
	g_assert_true(result != original);
	g_assert_cmpint(GPOINTER_TO_INT(g_object_get_data(result, "generation")), ==, 2);
}

/* disconnects a handler that has not run yet, then itself */
typedef struct {
	LfHookBus *bus;
	guint      victim;
	guint      self_id;
	GString   *log;
} Disconnector;

static gboolean
disconnecting_handler(
	LfHookEvent *event,
	gpointer     user_data
){
	Disconnector *d;

	(void)event;
	d = (Disconnector *)user_data;
	g_string_append(d->log, "D");
	lf_hook_bus_disconnect(d->bus, d->victim);
	lf_hook_bus_disconnect(d->bus, d->self_id);
	return FALSE;
}

static void
count_destroy(gpointer data)
{
	(*(gint *)data)++;
}

static gboolean
noop_handler(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	(void)user_data;
	return FALSE;
}

static void
test_reentrant_disconnect(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfHookBus) bus = NULL;
	Disconnector d;
	gint destroyed;

	(void)data;
	bus = lf_hook_bus_new();
	destroyed = 0;

	d.bus = bus;
	d.log = f->log;
	d.self_id = lf_hook_bus_connect(bus, LF_HOOK_STARTUP, disconnecting_handler, &d, NULL, 0);
	d.victim = lf_hook_bus_connect(bus, LF_HOOK_STARTUP, record_handler, recorder(f, "V"), g_free, 1);
	lf_hook_bus_connect(bus, LF_HOOK_STARTUP, record_handler, recorder(f, "K"), g_free, 2);
	lf_hook_bus_connect(bus, LF_HOOK_STARTUP, noop_handler, &destroyed, count_destroy, 3);

	/* the victim is skipped even though it was in the snapshot */
	lf_hook_bus_emit_simple(bus, LF_HOOK_STARTUP);
	g_assert_cmpstr(f->log->str, ==, "DK");
	g_assert_cmpuint(lf_hook_bus_get_handler_count(bus, LF_HOOK_STARTUP), ==, 2);

	g_string_truncate(f->log, 0);
	lf_hook_bus_emit_simple(bus, LF_HOOK_STARTUP);
	g_assert_cmpstr(f->log->str, ==, "K");

	/* destroy notify runs once the bus drops the handler */
	g_assert_cmpint(destroyed, ==, 0);
	g_clear_object(&bus);
	g_assert_cmpint(destroyed, ==, 1);
}

static void
test_owner(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfHookBus) bus = NULL;

	(void)data;
	bus = lf_hook_bus_new();

	lf_hook_bus_connect_full(bus, LF_HOOK_STARTUP, "mod-a", record_handler,
	                         recorder(f, "a"), g_free, 0);
	lf_hook_bus_set_default_owner(bus, "c-config");
	lf_hook_bus_connect(bus, LF_HOOK_STARTUP, record_handler, recorder(f, "c"), g_free, 0);
	lf_hook_bus_connect(bus, LF_HOOK_SHUTDOWN, record_handler, recorder(f, "C"), g_free, 0);
	lf_hook_bus_set_default_owner(bus, NULL);
	lf_hook_bus_connect(bus, LF_HOOK_STARTUP, record_handler, recorder(f, "n"), g_free, 0);

	g_assert_cmpuint(lf_hook_bus_disconnect_owner(bus, "c-config"), ==, 2);
	g_assert_cmpuint(lf_hook_bus_disconnect_owner(bus, "nobody"), ==, 0);

	lf_hook_bus_emit_simple(bus, LF_HOOK_STARTUP);
	lf_hook_bus_emit_simple(bus, LF_HOOK_SHUTDOWN);
	g_assert_cmpstr(f->log->str, ==, "an");
}

static void
test_connect_by_name(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfHookBus) bus = NULL;
	g_autoptr(GError) error = NULL;
	gint destroyed;
	guint id;

	(void)data;
	bus = lf_hook_bus_new();
	destroyed = 0;

	id = lf_hook_bus_connect_by_name(bus, "location-enter", NULL, record_handler,
	                                 recorder(f, "L"), g_free, 0, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(id, >, 0);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(bus, LF_HOOK_LOCATION_ENTER), ==, 1);

	/* an unknown name fails and still releases the user data */
	id = lf_hook_bus_connect_by_name(bus, "no-such-hook", NULL, noop_handler,
	                                 &destroyed, count_destroy, 0, &error);
	g_assert_cmpuint(id, ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_assert_cmpint(destroyed, ==, 1);
	g_clear_error(&error);

	id = lf_hook_bus_connect_by_name(bus, "last", NULL, noop_handler, NULL, NULL, 0, &error);
	g_assert_cmpuint(id, ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

static void
test_reduction_table(void)
{
	g_assert_cmpint(lf_hook_point_get_reduction(LF_HOOK_STARTUP), ==, LF_HOOK_REDUCTION_BROADCAST);
	g_assert_cmpint(lf_hook_point_get_reduction(LF_HOOK_INPUT_ACTION), ==, LF_HOOK_REDUCTION_CONSUMABLE);
	g_assert_cmpint(lf_hook_point_get_reduction(LF_HOOK_ASSET_MODEL), ==, LF_HOOK_REDUCTION_TRANSFORM);
	g_assert_cmpint(lf_hook_point_get_reduction(LF_HOOK_ENTER_BUILDING), ==, LF_HOOK_REDUCTION_DECISION);
}

static void
test_event_fields(void)
{
	g_autoptr(LfHookEvent) event = NULL;
	g_autoptr(GVariant) variant = NULL;
	g_autoptr(GObject) obj = NULL;
	g_auto(GStrv) fields = NULL;
	const gchar *s;
	gint64 i;
	gdouble d;
	gboolean b;

	event = lf_hook_event_new(LF_HOOK_LOCATION_ENTER);
	lf_hook_event_set_string(event, "location-name", "Daggerfall");
	lf_hook_event_set_int(event, "map-x", 207);
	lf_hook_event_set_double(event, "distance", 1.5);
	lf_hook_event_set_boolean(event, "walled", TRUE);
	obj = (GObject *)g_object_new(G_TYPE_OBJECT, NULL);
	lf_hook_event_set_object(event, "player", obj);

	g_assert_cmpstr(lf_hook_event_get_string(event, "location-name"), ==, "Daggerfall");
	g_assert_cmpint(lf_hook_event_get_int(event, "map-x", -1), ==, 207);
	g_assert_cmpfloat(lf_hook_event_get_double(event, "map-x", 0.0), ==, 207.0);
	g_assert_cmpfloat(lf_hook_event_get_double(event, "distance", 0.0), ==, 1.5);
	g_assert_true(lf_hook_event_get_boolean(event, "walled", FALSE));
	g_assert_true(lf_hook_event_get_object(event, "player") == obj);

	/* wrong-type and absent lookups return the default */
	g_assert_null(lf_hook_event_get_string(event, "map-x"));
	g_assert_cmpint(lf_hook_event_get_int(event, "location-name", -7), ==, -7);
	g_assert_false(lf_hook_event_has_field(event, "nope"));

	fields = lf_hook_event_list_fields(event);
	g_assert_cmpuint(g_strv_length(fields), ==, 5);
	g_assert_cmpstr(fields[0], ==, "distance");

	/* the variant holds scalars plus the hook name, never objects */
	variant = lf_hook_event_to_variant(event);
	g_assert_true(g_variant_is_of_type(variant, G_VARIANT_TYPE_VARDICT));
	g_assert_true(g_variant_lookup(variant, "hook", "&s", &s));
	g_assert_cmpstr(s, ==, "location-enter");
	g_assert_true(g_variant_lookup(variant, "map-x", "x", &i));
	g_assert_cmpint(i, ==, 207);
	g_assert_true(g_variant_lookup(variant, "distance", "d", &d));
	g_assert_true(g_variant_lookup(variant, "walled", "b", &b));
	g_assert_null(g_variant_lookup_value(variant, "player", NULL));

	lf_hook_event_set_string(event, "location-name", NULL);
	g_assert_false(lf_hook_event_has_field(event, "location-name"));
}

static void
test_default_bus(void)
{
	g_assert_true(lf_hook_bus_get_default() == lf_hook_bus_get_default());
	g_assert_true(LF_IS_HOOK_BUS(lf_hook_bus_get_default()));
}

/* the gaps unit: a budget function is told each handler's owner and time */
typedef struct {
	guint  calls;
	gchar *last_owner;
	gint64 slow_us;
} Budget;

static void
on_budget(
	LfHookBus   *bus,
	const gchar *owner,
	LfHookPoint  point,
	gint64       elapsed_us,
	gpointer     user_data
){
	Budget *budget;

	(void)bus;
	g_assert_cmpint(point, ==, LF_HOOK_LOCATION_ENTER);
	g_assert_cmpint(elapsed_us, >=, 0);
	budget = (Budget *)user_data;
	budget->calls++;
	g_free(budget->last_owner);
	budget->last_owner = g_strdup(owner);
	if (g_strcmp0(owner, "slow") == 0)
		budget->slow_us = elapsed_us;
}

static gboolean
quick_handler(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	(void)user_data;
	return FALSE;
}

static gboolean
slow_handler(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	(void)user_data;
	g_usleep(3000);
	return FALSE;
}

static void
budget_freed(gpointer data)
{
	*(gboolean *)data = TRUE;
}

static void
test_budget_func(void)
{
	g_autoptr(LfHookBus) bus = NULL;
	g_autoptr(LfHookEvent) event = NULL;
	g_autoptr(GObject) thing = NULL;
	g_auto(GStrv) keys = NULL;
	Budget budget = { 0, NULL, 0 };
	gboolean freed = FALSE;

	bus = lf_hook_bus_new();
	lf_hook_bus_connect_full(bus, LF_HOOK_LOCATION_ENTER, "quick", quick_handler, NULL, NULL, 0);
	lf_hook_bus_connect_full(bus, LF_HOOK_LOCATION_ENTER, "slow", slow_handler, NULL, NULL, 1);
	/* nothing timed without a function */
	lf_hook_bus_emit_simple(bus, LF_HOOK_LOCATION_ENTER);
	g_assert_cmpuint(budget.calls, ==, 0);
	lf_hook_bus_set_budget_func(bus, on_budget, &budget, NULL);
	lf_hook_bus_emit_simple(bus, LF_HOOK_LOCATION_ENTER);
	g_assert_cmpuint(budget.calls, ==, 2);
	g_assert_cmpstr(budget.last_owner, ==, "slow");
	g_assert_cmpint(budget.slow_us, >=, 3000);
	/* replaced: the old data's destroy runs; NULL stops the timing */
	lf_hook_bus_set_budget_func(bus, on_budget, &freed, budget_freed);
	lf_hook_bus_set_budget_func(bus, NULL, NULL, NULL);
	g_assert_true(freed);
	lf_hook_bus_emit_simple(bus, LF_HOOK_LOCATION_ENTER);
	g_assert_cmpuint(budget.calls, ==, 2);
	g_free(budget.last_owner);

	/* an event names its object fields */
	event = lf_hook_event_new(LF_HOOK_LOCATION_ENTER);
	thing = g_object_new(G_TYPE_OBJECT, NULL);
	lf_hook_event_set_object(event, "zeta", thing);
	lf_hook_event_set_object(event, "alpha", thing);
	lf_hook_event_set_int(event, "count", 3);
	keys = lf_hook_event_list_object_keys(event);
	g_assert_cmpuint(g_strv_length(keys), ==, 2);
	g_assert_cmpstr(keys[0], ==, "alpha");
	g_assert_cmpstr(keys[1], ==, "zeta");
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, NULL);

	g_test_add("/hook-bus/priority-order", Fixture, NULL,
	           fixture_setup, test_priority_order, fixture_teardown);
	g_test_add("/hook-bus/consumable", Fixture, NULL,
	           fixture_setup, test_consumable, fixture_teardown);
	g_test_add("/hook-bus/consumable-unhandled", Fixture, NULL,
	           fixture_setup, test_consumable_unhandled, fixture_teardown);
	g_test_add("/hook-bus/decision", Fixture, NULL,
	           fixture_setup, test_decision, fixture_teardown);
	g_test_add("/hook-bus/transform", Fixture, NULL,
	           fixture_setup, test_transform, fixture_teardown);
	g_test_add("/hook-bus/reentrant-disconnect", Fixture, NULL,
	           fixture_setup, test_reentrant_disconnect, fixture_teardown);
	g_test_add("/hook-bus/owner", Fixture, NULL,
	           fixture_setup, test_owner, fixture_teardown);
	g_test_add("/hook-bus/connect-by-name", Fixture, NULL,
	           fixture_setup, test_connect_by_name, fixture_teardown);
	g_test_add_func("/hook-bus/reduction-table", test_reduction_table);
	g_test_add_func("/hook-event/fields", test_event_fields);
	g_test_add_func("/hook-bus/default", test_default_bus);
	g_test_add_func("/hook-bus/budget-func", test_budget_func);

	return g_test_run();
}
