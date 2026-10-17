/*
 * lf-map-pins.c - the player's own named pins on the travel map and the
 * automaps
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.8 (docs/explore/map-pins.org).  Re-derived from the
 * behaviour of Daggerfall Online's personal map notes: no code ported.
 * The pins live in an array in the order they were placed; ids grow and
 * are never reused while the character lives, so a script or the
 * chosen pin never points at another pin after a removal.
 */

#include "librefall.h"
#include "save/lf-save-migrations-private.h"

#include <math.h>
#include <string.h>

#define PINS_DATA_KEY   "lf-map-pins"
#define PINS_HOOK_OWNER "map-pins"
#define STATE_TYPE      "a(usiisbddd)"

G_DEFINE_BOXED_TYPE(LfMapPin, lf_map_pin, lf_map_pin_ref, lf_map_pin_unref)

struct _LfMapPins {
	GObject     parent_instance;

	GPtrArray  *pins;       /* LfMapPin *, owned */
	guint       next_id;
	guint       chosen;
	LfSession  *session;    /* weak */
	LfHookBus  *hooks;      /* owned, nullable */
	gchar      *owner;      /* this instance's hook owner: sessions share a bus */
	guint       new_game_id;
};

enum {
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE(LfMapPins, lf_map_pins, G_TYPE_OBJECT)

/* --- the boxed pin --- */

static LfMapPin *
pin_new(
	guint          id,
	const gchar   *name,
	gint           map_x,
	gint           map_y,
	const gchar   *space,
	const gdouble *position
){
	LfMapPin *pin;

	pin = g_new0(LfMapPin, 1);
	pin->ref_count = 1;
	pin->id = id;
	pin->name = g_strdup(name);
	pin->map_x = map_x;
	pin->map_y = map_y;
	pin->space = space != NULL && space[0] != '\0' ? g_strdup(space) : NULL;
	if (position != NULL) {
		pin->has_position = TRUE;
		memcpy(pin->position, position, sizeof(pin->position));
	}
	return pin;
}

static LfMapPin *
pin_copy(const LfMapPin *pin)
{
	return pin_new(pin->id, pin->name, pin->map_x, pin->map_y, pin->space,
	               pin->has_position ? pin->position : NULL);
}

LfMapPin *
lf_map_pin_ref(LfMapPin *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_map_pin_unref(LfMapPin *self)
{
	g_return_if_fail(self != NULL);
	if (g_atomic_int_dec_and_test(&self->ref_count)) {
		g_free(self->name);
		g_free(self->space);
		g_free(self);
	}
}

/* --- the object --- */

static void
lf_map_pins_dispose(GObject *object)
{
	LfMapPins *self;

	self = LF_MAP_PINS(object);
	if (self->hooks != NULL) {
		lf_hook_bus_disconnect_owner(self->hooks, self->owner);
		g_clear_object(&self->hooks);
	}
	g_clear_pointer(&self->owner, g_free);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	G_OBJECT_CLASS(lf_map_pins_parent_class)->dispose(object);
}

static void
lf_map_pins_finalize(GObject *object)
{
	g_ptr_array_unref(LF_MAP_PINS(object)->pins);
	G_OBJECT_CLASS(lf_map_pins_parent_class)->finalize(object);
}

static void
lf_map_pins_class_init(LfMapPinsClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_map_pins_dispose;
	object_class->finalize = lf_map_pins_finalize;

	/**
	 * LfMapPins::changed:
	 * @self: the pins
	 *
	 * After every change of the pins or the chosen one.
	 */
	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                       0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lf_map_pins_init(LfMapPins *self)
{
	self->pins = g_ptr_array_new_with_free_func((GDestroyNotify)lf_map_pin_unref);
	self->next_id = 1;
}

LfMapPins *
lf_map_pins_new(void)
{
	return (LfMapPins *)g_object_new(LF_TYPE_MAP_PINS, NULL);
}

static void
emit_changed(LfMapPins *self)
{
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

/* the index of a pin, -1 when none */
static gint
find_index(
	LfMapPins *self,
	guint      id
){
	guint i;

	for (i = 0; id != 0 && i < self->pins->len; i++) {
		if (((LfMapPin *)g_ptr_array_index(self->pins, i))->id == id)
			return (gint)i;
	}
	return -1;
}

/* a name trimmed and cut to the limit, NULL when empty */
static gchar *
clean_name(const gchar *name)
{
	g_autofree gchar *trimmed = NULL;

	if (name == NULL || !g_utf8_validate(name, -1, NULL))
		return NULL;
	trimmed = g_strstrip(g_strdup(name));
	if (trimmed[0] == '\0')
		return NULL;
	if (g_utf8_strlen(trimmed, -1) > LF_MAP_PIN_NAME_MAX)
		return g_utf8_substring(trimmed, 0, LF_MAP_PIN_NAME_MAX);
	return g_steal_pointer(&trimmed);
}

guint
lf_map_pins_add(
	LfMapPins     *self,
	const gchar   *name,
	gint           map_x,
	gint           map_y,
	const gchar   *space,
	const gdouble *position,
	GError       **error
){
	g_autofree gchar *clean = NULL;
	LfMapPin *pin;

	g_return_val_if_fail(LF_IS_MAP_PINS(self), 0);
	g_return_val_if_fail(error == NULL || *error == NULL, 0);

	clean = clean_name(name);
	if (clean == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a pin needs a name");
		return 0;
	}
	if (space != NULL && space[0] != '\0' && position == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a pin in \"%s\" needs a position", space);
		return 0;
	}
	if ((space == NULL || space[0] == '\0') && (map_x < 0 || map_y < 0)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a location pin needs a map pixel");
		return 0;
	}
	if (self->pins->len >= LF_MAP_PINS_MAX) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "at most %d pins", LF_MAP_PINS_MAX);
		return 0;
	}
	pin = pin_new(self->next_id++, clean, map_x, map_y, space,
	              space != NULL && space[0] != '\0' ? position : NULL);
	g_ptr_array_add(self->pins, pin);
	emit_changed(self);
	return pin->id;
}

guint
lf_map_pins_add_here(
	LfMapPins    *self,
	LfSession    *session,
	const gchar  *name,
	GError      **error
){
	g_autofree gchar *space = NULL;
	g_autofree gchar *fallback = NULL;
	LfWorld *world;
	LfSpace kind;
	gfloat feet[3];
	gdouble position[3];
	gint map_x;
	gint map_y;

	g_return_val_if_fail(LF_IS_MAP_PINS(self), 0);
	g_return_val_if_fail(LF_IS_SESSION(session), 0);

	world = lf_session_get_world(session);
	kind = world != NULL ? lf_world_get_space(world) : LF_SPACE_NONE;
	if (kind == LF_SPACE_NONE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "no world to pin");
		return 0;
	}
	if (!lf_world_get_map_pixel(world, &map_x, &map_y)) {
		map_x = -1;
		map_y = -1;
	}
	lf_session_get_player_position(session, feet);
	space = lf_world_get_space_key(world);
	position[0] = feet[0];
	position[1] = feet[1];
	position[2] = feet[2];
	/* outside, the floating origin moves: keep world coordinates */
	if (kind == LF_SPACE_EXTERIOR && lf_world_get_overworld(world) != NULL) {
		lf_streaming_plan_engine_to_world(lf_overworld_get_streaming_plan(lf_world_get_overworld(world)),
		                                  feet, &position[0], &position[2]);
	}
	if (name == NULL) {
		fallback = g_strdup_printf("Pin %u", self->next_id);
		name = fallback;
	}
	return lf_map_pins_add(self, name, map_x, map_y, space, position, error);
}

gboolean
lf_map_pins_remove(
	LfMapPins *self,
	guint      id
){
	gint index;

	g_return_val_if_fail(LF_IS_MAP_PINS(self), FALSE);

	index = find_index(self, id);
	if (index < 0)
		return FALSE;
	g_ptr_array_remove_index(self->pins, (guint)index);
	if (self->chosen == id)
		self->chosen = 0;
	emit_changed(self);
	return TRUE;
}

gboolean
lf_map_pins_rename(
	LfMapPins    *self,
	guint         id,
	const gchar  *name,
	GError      **error
){
	g_autofree gchar *clean = NULL;
	LfMapPin *pin;
	gint index;

	g_return_val_if_fail(LF_IS_MAP_PINS(self), FALSE);

	index = find_index(self, id);
	if (index < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no pin %u", id);
		return FALSE;
	}
	clean = clean_name(name);
	if (clean == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a pin needs a name");
		return FALSE;
	}
	pin = (LfMapPin *)g_ptr_array_index(self->pins, (guint)index);
	g_free(pin->name);
	pin->name = g_steal_pointer(&clean);
	emit_changed(self);
	return TRUE;
}

guint
lf_map_pins_find_location(
	LfMapPins *self,
	gint       map_x,
	gint       map_y
){
	guint i;

	g_return_val_if_fail(LF_IS_MAP_PINS(self), 0);

	for (i = 0; i < self->pins->len; i++) {
		LfMapPin *pin;

		pin = (LfMapPin *)g_ptr_array_index(self->pins, i);
		if (pin->space == NULL && pin->map_x == map_x && pin->map_y == map_y)
			return pin->id;
	}
	return 0;
}

guint
lf_map_pins_toggle_location(
	LfMapPins   *self,
	gint         map_x,
	gint         map_y,
	const gchar *name
){
	g_autoptr(GError) error = NULL;
	guint id;

	g_return_val_if_fail(LF_IS_MAP_PINS(self), 0);

	id = lf_map_pins_find_location(self, map_x, map_y);
	if (id != 0) {
		lf_map_pins_remove(self, id);
		return 0;
	}
	id = lf_map_pins_add(self, name != NULL ? name : "Pin", map_x, map_y, NULL, NULL, &error);
	if (id == 0)
		g_message("map pins: %s", error->message);
	return id;
}

/* whether a spot pin belongs to the space the player is in */
static gboolean
pin_in_space(
	const LfMapPin *pin,
	const gchar    *space,
	gint            map_x,
	gint            map_y
){
	if (pin->space == NULL || !pin->has_position || g_strcmp0(pin->space, space) != 0)
		return FALSE;
	/* "exterior" is every town: the spot's own pixel need not match (the
	 * overworld streams across pixels), inside spaces carry their pixel */
	(void)map_x;
	(void)map_y;
	return TRUE;
}

gboolean
lf_map_pins_resolve(
	LfMapPins *self,
	LfSession *session,
	guint      id,
	gfloat    *out_position
){
	g_autofree gchar *space = NULL;
	LfMapPin *pin;
	LfWorld *world;
	LfOverworld *overworld;
	gint index;
	gint map_x;
	gint map_y;

	g_return_val_if_fail(LF_IS_MAP_PINS(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(out_position != NULL, FALSE);

	index = find_index(self, id);
	world = lf_session_get_world(session);
	if (index < 0 || world == NULL || lf_world_get_space(world) == LF_SPACE_NONE)
		return FALSE;
	pin = (LfMapPin *)g_ptr_array_index(self->pins, (guint)index);
	space = lf_world_get_space_key(world);
	if (!lf_world_get_map_pixel(world, &map_x, &map_y)) {
		map_x = -1;
		map_y = -1;
	}
	overworld = lf_world_get_overworld(world);

	/* a spot of this space */
	if (pin_in_space(pin, space, map_x, map_y)) {
		if (lf_world_get_space(world) == LF_SPACE_EXTERIOR) {
			if (overworld == NULL)
				return FALSE;
			lf_streaming_plan_world_to_engine(lf_overworld_get_streaming_plan(overworld),
			                                  pin->position[0], pin->position[2], out_position);
			out_position[1] = (gfloat)pin->position[1];
		} else {
			out_position[0] = (gfloat)pin->position[0];
			out_position[1] = (gfloat)pin->position[1];
			out_position[2] = (gfloat)pin->position[2];
		}
		return TRUE;
	}
	/* outside: a location pin, or an inside spot, points at its location */
	if (lf_world_get_space(world) != LF_SPACE_EXTERIOR || overworld == NULL ||
	    pin->map_x < 0 || pin->map_y < 0)
		return FALSE;
	if (!lf_overworld_get_map_pixel_start(overworld, pin->map_x, pin->map_y, out_position)) {
		gint world_x;
		gint world_z;
		gfloat feet[3];
		gfloat height;

		lf_map_coords_map_pixel_to_world_coord(pin->map_x, pin->map_y, &world_x, &world_z);
		lf_streaming_plan_world_to_engine(lf_overworld_get_streaming_plan(overworld),
		                                  (gdouble)world_x + (gdouble)LF_WORLD_MAP_TERRAIN_DIM * 0.5,
		                                  (gdouble)world_z + (gdouble)LF_WORLD_MAP_TERRAIN_DIM * 0.5,
		                                  out_position);
		lf_session_get_player_position(session, feet);
		out_position[1] = feet[1];
		if (lf_overworld_get_ground_height(overworld, out_position[0], out_position[2], &height))
			out_position[1] = height;
	}
	return TRUE;
}

guint
lf_map_pins_find_near(
	LfMapPins *self,
	LfSession *session,
	gfloat     radius
){
	gfloat feet[3];
	gfloat best;
	guint found;
	guint i;

	g_return_val_if_fail(LF_IS_MAP_PINS(self), 0);
	g_return_val_if_fail(LF_IS_SESSION(session), 0);

	lf_session_get_player_position(session, feet);
	found = 0;
	best = radius;
	for (i = 0; i < self->pins->len; i++) {
		LfMapPin *pin;
		gfloat where[3];
		gfloat d;

		pin = (LfMapPin *)g_ptr_array_index(self->pins, i);
		if (pin->space == NULL || !lf_map_pins_resolve(self, session, pin->id, where))
			continue;
		d = sqrtf((where[0] - feet[0]) * (where[0] - feet[0]) +
		          (where[1] - feet[1]) * (where[1] - feet[1]) +
		          (where[2] - feet[2]) * (where[2] - feet[2]));
		if (d <= best) {
			best = d;
			found = pin->id;
		}
	}
	return found;
}

LfMapPin *
lf_map_pins_get(
	LfMapPins *self,
	guint      id
){
	gint index;

	g_return_val_if_fail(LF_IS_MAP_PINS(self), NULL);

	index = find_index(self, id);
	return index >= 0 ? pin_copy((LfMapPin *)g_ptr_array_index(self->pins, (guint)index)) : NULL;
}

GPtrArray *
lf_map_pins_list(LfMapPins *self)
{
	GPtrArray *list;
	guint i;

	g_return_val_if_fail(LF_IS_MAP_PINS(self), NULL);

	list = g_ptr_array_new_with_free_func((GDestroyNotify)lf_map_pin_unref);
	for (i = 0; i < self->pins->len; i++)
		g_ptr_array_add(list, pin_copy((LfMapPin *)g_ptr_array_index(self->pins, i)));
	return list;
}

guint
lf_map_pins_get_count(LfMapPins *self)
{
	g_return_val_if_fail(LF_IS_MAP_PINS(self), 0);
	return self->pins->len;
}

gboolean
lf_map_pins_set_chosen(
	LfMapPins *self,
	guint      id
){
	g_return_val_if_fail(LF_IS_MAP_PINS(self), FALSE);

	if (id != 0 && find_index(self, id) < 0)
		return FALSE;
	if (self->chosen != id) {
		self->chosen = id;
		emit_changed(self);
	}
	return TRUE;
}

guint
lf_map_pins_get_chosen(LfMapPins *self)
{
	g_return_val_if_fail(LF_IS_MAP_PINS(self), 0);
	return self->chosen;
}

void
lf_map_pins_clear(LfMapPins *self)
{
	g_return_if_fail(LF_IS_MAP_PINS(self));

	g_ptr_array_set_size(self->pins, 0);
	self->next_id = 1;
	self->chosen = 0;
	emit_changed(self);
}

gfloat *
lf_map_pins_get_space_points(
	LfMapPins *self,
	LfSession *session,
	guint     *n_floats
){
	GArray *points;
	guint i;

	g_return_val_if_fail(LF_IS_MAP_PINS(self), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(n_floats != NULL, NULL);

	*n_floats = 0;
	points = g_array_new(FALSE, FALSE, sizeof(gfloat));
	for (i = 0; i < self->pins->len; i++) {
		LfMapPin *pin;
		gfloat where[3];

		pin = (LfMapPin *)g_ptr_array_index(self->pins, i);
		if (pin->space != NULL && lf_map_pins_resolve(self, session, pin->id, where))
			g_array_append_vals(points, where, 3);
	}
	if (points->len == 0) {
		g_array_unref(points);
		return NULL;
	}
	*n_floats = points->len;
	return (gfloat *)(gpointer)g_array_free(points, FALSE);
}

/* --- the save section --- */

GVariant *
lf_map_pins_save_state(LfMapPins *self)
{
	GVariantBuilder state;
	GVariantBuilder pins;
	guint i;

	g_return_val_if_fail(LF_IS_MAP_PINS(self), NULL);

	g_variant_builder_init(&pins, G_VARIANT_TYPE(STATE_TYPE));
	for (i = 0; i < self->pins->len; i++) {
		LfMapPin *pin;

		pin = (LfMapPin *)g_ptr_array_index(self->pins, i);
		g_variant_builder_add(&pins, "(usiisbddd)", pin->id, pin->name, pin->map_x, pin->map_y,
		                      pin->space != NULL ? pin->space : "", pin->has_position,
		                      pin->position[0], pin->position[1], pin->position[2]);
	}
	g_variant_builder_init(&state, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&state, "{sv}", "next-id", g_variant_new_uint32(self->next_id));
	g_variant_builder_add(&state, "{sv}", "chosen", g_variant_new_uint32(self->chosen));
	g_variant_builder_add(&state, "{sv}", "pins", g_variant_builder_end(&pins));
	return g_variant_builder_end(&state);
}

gboolean
lf_map_pins_restore_state(
	LfMapPins  *self,
	GVariant   *state,
	GError    **error
){
	g_autoptr(GVariant) list = NULL;
	g_autoptr(GPtrArray) pins = NULL;
	g_autoptr(GHashTable) ids = NULL;
	GVariantIter iter;
	guint next_id;
	guint chosen;
	guint id;
	const gchar *name;
	const gchar *space;
	gint map_x;
	gint map_y;
	gboolean has_position;
	gdouble position[3];

	g_return_val_if_fail(LF_IS_MAP_PINS(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	/* everything is checked before anything changes */
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "map pins: not an a{sv}");
		return FALSE;
	}
	list = g_variant_lookup_value(state, "pins", G_VARIANT_TYPE(STATE_TYPE));
	if (list == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "map pins: no %s \"pins\"", STATE_TYPE);
		return FALSE;
	}
	if (!g_variant_lookup(state, "next-id", "u", &next_id))
		next_id = 1;
	if (!g_variant_lookup(state, "chosen", "u", &chosen))
		chosen = 0;
	pins = g_ptr_array_new_with_free_func((GDestroyNotify)lf_map_pin_unref);
	ids = g_hash_table_new(g_direct_hash, g_direct_equal);
	g_variant_iter_init(&iter, list);
	while (g_variant_iter_next(&iter, "(u&sii&sbddd)", &id, &name, &map_x,
	                           &map_y, &space, &has_position, &position[0], &position[1],
	                           &position[2])) {
		g_autofree gchar *clean = NULL;

		clean = clean_name(name);
		if (id == 0 || clean == NULL || g_hash_table_contains(ids, GUINT_TO_POINTER(id)) ||
		    (space[0] != '\0' && !has_position) || pins->len >= LF_MAP_PINS_MAX) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "map pins: pin %u is not valid", id);
			return FALSE;
		}
		g_hash_table_add(ids, GUINT_TO_POINTER(id));
		g_ptr_array_add(pins, pin_new(id, clean, map_x, map_y, space, has_position ? position : NULL));
		next_id = MAX(next_id, id + 1);
	}
	if (chosen != 0 && !g_hash_table_contains(ids, GUINT_TO_POINTER(chosen)))
		chosen = 0;

	g_ptr_array_unref(self->pins);
	self->pins = g_steal_pointer(&pins);
	self->next_id = next_id;
	self->chosen = chosen;
	emit_changed(self);
	return TRUE;
}

/* --- attached to a session --- */

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_map_pins_save_state(LF_MAP_PINS(user_data));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;

	(void)error;
	/* a broken section costs the pins, never the character */
	if (!lf_map_pins_restore_state(LF_MAP_PINS(user_data), state, &local))
		g_message("map pins: save section skipped: %s", local->message);
	return TRUE;
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_map_pins_clear(LF_MAP_PINS(user_data));
	return FALSE;
}

LfMapPins *
lf_map_pins_attach(LfSession *session)
{
	LfMapPins *self;
	LfSaveGame *save;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_map_pins_get_for_session(session);
	if (self != NULL)
		return self;
	self = lf_map_pins_new();
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), PINS_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->owner = g_strdup_printf("%s:%p", PINS_HOOK_OWNER, (gpointer)self);
		self->new_game_id = lf_hook_bus_connect_full(self->hooks, LF_HOOK_NEW_GAME, self->owner,
		                                             on_new_game, self, NULL, 0);
	}
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_MAP_PINS_SAVE_SECTION, LF_SAVE_VERSION_MAP_PINS,
		                              section_save, section_load, g_object_ref(self), g_object_unref);
	return self;
}

LfMapPins *
lf_map_pins_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfMapPins *)g_object_get_data(G_OBJECT(session), PINS_DATA_KEY);
}
