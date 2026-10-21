/*
 * lf-chalk.c - a piece of chalk that marks a dungeon floor
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M23 (U23.4). Re-derived. No Piece of Chalk code, icon or text.
 *
 * General stores gain one template from this object's own table, including
 * the hermetic path where FALL.EXE templates are absent. Marks live in a
 * hash of the space key (lf_world_get_space_key()) and follow a downward
 * ray's normal, flipped to face up. The same spot within
 * LF_CHALK_CYCLE_RADIUS cycles arrow, cross, circle, square. Section
 * "chalk" version 1 holds them. NEW_GAME clears them. The 3D automap
 * appends the current space's points onto the quest marks.
 * chalk-place and chalk-remove are unbound catalogue actions.
 */

#include "librefall.h"

#include "items/lf-items-private.h"
#include "save/lf-save-migrations-private.h"

#include <math.h>
#include <string.h>

#define CHALK_DATA_KEY "lf-chalk"
#define CHALK_OWNER    "chalk"
#define CHALK_RAY      (4.0f)
#define CHALK_PRICE    (5)
#define CHALK_WEIGHT   (0.1)

typedef struct {
	gdouble x;
	gdouble y;
	gdouble z;
	gdouble nx;
	gdouble ny;
	gdouble nz;
	gint    icon;
} ChalkMark;

struct _LfChalk {
	GObject parent_instance;

	LfSession   *session;   /* weak */
	LfHookBus   *hooks;     /* owned, nullable */
	gchar       *owner;
	GHashTable  *spaces;    /* gchar* -> GArray of ChalkMark */
	LfItemTemplateTable *table; /* owned, nullable, lazy */
};

G_DEFINE_FINAL_TYPE(LfChalk, lf_chalk, G_TYPE_OBJECT)

static gboolean
option_on(LfChalk *self)
{
	gboolean on;

	if (self->session == NULL || lf_session_get_config(self->session) == NULL)
		return FALSE;
	on = FALSE;
	g_object_get(lf_session_get_config(self->session), "items-chalk", &on, NULL);
	return on;
}

static LfItemTemplateTable *
chalk_table(GError **error)
{
	LfItemTemplate tmpl;
	GVariantBuilder root;
	GVariantBuilder groups;
	GVariantBuilder entry;
	GVariantBuilder list;
	GVariantBuilder materials;
	GVariantBuilder textures;
	GVariantBuilder column;
	g_autoptr(GVariant) data = NULL;
	guint i;
	const gchar *columns[] = { "weight", "value", "condition", "plate-armor" };

	memset(&tmpl, 0, sizeof(tmpl));
	tmpl.index = 0;
	tmpl.name = (gchar *)LF_CHALK_ITEM_NAME;
	tmpl.base_price = CHALK_PRICE;
	tmpl.base_weight = CHALK_WEIGHT;
	tmpl.hit_points = 1;

	g_variant_builder_init(&list, G_VARIANT_TYPE("av"));
	g_variant_builder_add(&list, "v", g_variant_new_int64(0));
	g_variant_builder_init(&entry, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&entry, "{sv}", "group", g_variant_new_string("misc-items"));
	g_variant_builder_add(&entry, "{sv}", "templates", g_variant_builder_end(&list));
	g_variant_builder_init(&groups, G_VARIANT_TYPE("av"));
	g_variant_builder_add(&groups, "v", g_variant_builder_end(&entry));

	g_variant_builder_init(&materials, G_VARIANT_TYPE_VARDICT);
	for (i = 0; i < G_N_ELEMENTS(columns); i++) {
		guint n;

		g_variant_builder_init(&column, G_VARIANT_TYPE("av"));
		for (n = 0; n < LF_ITEM_MATERIAL_COUNT; n++)
			g_variant_builder_add(&column, "v", g_variant_new_int64(0));
		g_variant_builder_add(&materials, "{sv}", columns[i], g_variant_builder_end(&column));
	}
	g_variant_builder_add(&materials, "{sv}", "leather-armor", g_variant_new_int64(0));
	g_variant_builder_add(&materials, "{sv}", "chain-armor", g_variant_new_int64(0));

	g_variant_builder_init(&textures, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&textures, "{sv}", "armor-archive-female", g_variant_new_int64(0));
	g_variant_builder_add(&textures, "{sv}", "armor-archive-male", g_variant_new_int64(0));

	g_variant_builder_init(&root, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&root, "{sv}", "groups", g_variant_builder_end(&groups));
	g_variant_builder_add(&root, "{sv}", "materials", g_variant_builder_end(&materials));
	g_variant_builder_add(&root, "{sv}", "textures", g_variant_builder_end(&textures));
	data = g_variant_ref_sink(g_variant_builder_end(&root));
	return lf_item_template_table_new_from_data(NULL, &tmpl, 1, data, error);
}

static gboolean
ensure_table(
	LfChalk  *self,
	GError  **error
){
	g_autoptr(GError) local = NULL;

	if (self->table != NULL)
		return TRUE;
	self->table = chalk_table(&local);
	if (self->table == NULL) {
		g_debug("chalk: template was not built (%s)",
		        local != NULL ? local->message : "no table");
		g_propagate_error(error, g_steal_pointer(&local));
		return FALSE;
	}
	return TRUE;
}

static gchar *
space_key(LfChalk *self)
{
	LfWorld *world;

	if (self->session == NULL)
		return NULL;
	world = lf_session_get_world(self->session);
	if (world == NULL)
		return NULL;
	return lf_world_get_space_key(world);
}

static gboolean
in_dungeon(LfChalk *self)
{
	LfWorld *world;

	if (self->session == NULL)
		return FALSE;
	world = lf_session_get_world(self->session);
	return world != NULL && lf_world_get_space(world) == LF_SPACE_DUNGEON;
}

static GArray *
marks_for(
	LfChalk     *self,
	const gchar *key,
	gboolean     create
){
	GArray *marks;

	marks = (GArray *)g_hash_table_lookup(self->spaces, key);
	if (marks == NULL && create) {
		marks = g_array_new(FALSE, FALSE, sizeof(ChalkMark));
		g_hash_table_insert(self->spaces, g_strdup(key), marks);
	}
	return marks;
}

static gboolean
carrying_chalk(LfChalk *self)
{
	LfPlayer *player;
	LfItemCollection *items;
	guint i;

	if (self->session == NULL)
		return FALSE;
	player = lf_session_get_player(self->session);
	if (player == NULL)
		return FALSE;
	items = lf_entity_get_items(LF_ENTITY(player));
	if (items == NULL)
		return FALSE;
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		g_autofree gchar *name = NULL;

		name = lf_item_get_name(lf_item_collection_get_item(items, i));
		if (g_strcmp0(name, LF_CHALK_ITEM_NAME) == 0)
			return TRUE;
	}
	return FALSE;
}

static void
face_up(
	gdouble *nx,
	gdouble *ny,
	gdouble *nz
){
	gdouble len;

	if (*ny < 0.0) {
		*nx = -*nx;
		*ny = -*ny;
		*nz = -*nz;
	}
	len = sqrt((*nx) * (*nx) + (*ny) * (*ny) + (*nz) * (*nz));
	if (len < 1e-8) {
		*nx = 0.0;
		*ny = 1.0;
		*nz = 0.0;
		return;
	}
	*nx /= len;
	*ny /= len;
	*nz /= len;
}

static gdouble
mark_distance(
	const ChalkMark *mark,
	gdouble          x,
	gdouble          y,
	gdouble          z
){
	gdouble dx;
	gdouble dy;
	gdouble dz;

	dx = mark->x - x;
	dy = mark->y - y;
	dz = mark->z - z;
	return sqrt(dx * dx + dy * dy + dz * dz);
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	LfChalk *self;

	(void)event;
	self = LF_CHALK(user_data);
	g_hash_table_remove_all(self->spaces);
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* Save                                                                 */

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	LfChalk *self;
	GVariantBuilder root;
	GVariantBuilder spaces;
	GHashTableIter iter;
	gpointer key;
	gpointer value;

	(void)error;
	self = LF_CHALK(user_data);
	g_variant_builder_init(&spaces, G_VARIANT_TYPE_VARDICT);
	g_hash_table_iter_init(&iter, self->spaces);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		GArray *marks;
		GVariantBuilder list;
		guint i;

		marks = (GArray *)value;
		g_variant_builder_init(&list, G_VARIANT_TYPE("av"));
		for (i = 0; i < marks->len; i++) {
			ChalkMark *mark;
			GVariantBuilder one;

			mark = &g_array_index(marks, ChalkMark, i);
			g_variant_builder_init(&one, G_VARIANT_TYPE_VARDICT);
			g_variant_builder_add(&one, "{sv}", "x", g_variant_new_double(mark->x));
			g_variant_builder_add(&one, "{sv}", "y", g_variant_new_double(mark->y));
			g_variant_builder_add(&one, "{sv}", "z", g_variant_new_double(mark->z));
			g_variant_builder_add(&one, "{sv}", "nx", g_variant_new_double(mark->nx));
			g_variant_builder_add(&one, "{sv}", "ny", g_variant_new_double(mark->ny));
			g_variant_builder_add(&one, "{sv}", "nz", g_variant_new_double(mark->nz));
			g_variant_builder_add(&one, "{sv}", "icon", g_variant_new_int32(mark->icon));
			g_variant_builder_add(&list, "v", g_variant_builder_end(&one));
		}
		g_variant_builder_add(&spaces, "{sv}", (const gchar *)key, g_variant_builder_end(&list));
	}
	g_variant_builder_init(&root, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&root, "{sv}", "spaces", g_variant_builder_end(&spaces));
	return g_variant_ref_sink(g_variant_builder_end(&root));
}

static gboolean
read_mark(
	GVariant  *one,
	ChalkMark *mark,
	GError   **error
){
	if (!g_variant_is_of_type(one, G_VARIANT_TYPE_VARDICT) ||
	    !g_variant_lookup(one, "x", "d", &mark->x) ||
	    !g_variant_lookup(one, "y", "d", &mark->y) ||
	    !g_variant_lookup(one, "z", "d", &mark->z) ||
	    !g_variant_lookup(one, "nx", "d", &mark->nx) ||
	    !g_variant_lookup(one, "ny", "d", &mark->ny) ||
	    !g_variant_lookup(one, "nz", "d", &mark->nz) ||
	    !g_variant_lookup(one, "icon", "i", &mark->icon)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "chalk: a mark is incomplete");
		return FALSE;
	}
	if (!isfinite(mark->x) || !isfinite(mark->y) || !isfinite(mark->z) ||
	    !isfinite(mark->nx) || !isfinite(mark->ny) || !isfinite(mark->nz) ||
	    mark->icon < 0 || mark->icon >= LF_CHALK_ICON_COUNT) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "chalk: a mark is out of range");
		return FALSE;
	}
	return TRUE;
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	LfChalk *self;
	g_autoptr(GVariant) spaces = NULL;
	g_autoptr(GHashTable) next = NULL;
	GVariantIter iter;
	const gchar *key;
	GVariant *value;
	gboolean failed;

	self = LF_CHALK(user_data);
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "chalk: state is not a mapping");
		return FALSE;
	}
	spaces = g_variant_lookup_value(state, "spaces", NULL);
	if (spaces == NULL) {
		g_hash_table_remove_all(self->spaces);
		return TRUE;
	}
	if (!g_variant_is_of_type(spaces, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "chalk: \"spaces\" is not a mapping");
		return FALSE;
	}
	next = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)g_array_unref);
	g_variant_iter_init(&iter, spaces);
	failed = FALSE;
	while (g_variant_iter_next(&iter, "{&sv}", &key, &value)) {
		g_autoptr(GArray) marks = NULL;
		gsize n;
		gsize i;

		if (!g_variant_is_of_type(value, G_VARIANT_TYPE("av"))) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "chalk: marks of \"%s\" are not a list", key);
			g_variant_unref(value);
			failed = TRUE;
			break;
		}
		marks = g_array_new(FALSE, FALSE, sizeof(ChalkMark));
		n = g_variant_n_children(value);
		for (i = 0; i < n; i++) {
			g_autoptr(GVariant) child = NULL;
			g_autoptr(GVariant) one = NULL;
			ChalkMark mark;

			child = g_variant_get_child_value(value, i);
			one = g_variant_get_variant(child);
			memset(&mark, 0, sizeof(mark));
			if (!read_mark(one, &mark, error)) {
				failed = TRUE;
				break;
			}
			g_array_append_val(marks, mark);
		}
		if (failed) {
			g_variant_unref(value);
			break;
		}
		g_hash_table_insert(next, g_strdup(key), g_steal_pointer(&marks));
		g_variant_unref(value);
	}
	if (failed)
		return FALSE;
	g_hash_table_unref(self->spaces);
	self->spaces = (GHashTable *)g_steal_pointer(&next);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Type                                                                 */

static void
lf_chalk_dispose(GObject *object)
{
	LfChalk *self;

	self = LF_CHALK(object);
	if (self->hooks != NULL && self->owner != NULL)
		lf_hook_bus_disconnect_owner(self->hooks, self->owner);
	g_clear_object(&self->hooks);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	g_clear_object(&self->table);
	G_OBJECT_CLASS(lf_chalk_parent_class)->dispose(object);
}

static void
lf_chalk_finalize(GObject *object)
{
	LfChalk *self;

	self = LF_CHALK(object);
	g_free(self->owner);
	g_clear_pointer(&self->spaces, g_hash_table_unref);
	G_OBJECT_CLASS(lf_chalk_parent_class)->finalize(object);
}

static void
lf_chalk_class_init(LfChalkClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_chalk_dispose;
	object_class->finalize = lf_chalk_finalize;
}

static void
lf_chalk_init(LfChalk *self)
{
	self->spaces = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)g_array_unref);
}

LfChalk *
lf_chalk_attach(LfSession *session)
{
	LfChalk *self;
	LfSaveGame *save;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_chalk_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfChalk *)g_object_new(LF_TYPE_CHALK, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), CHALK_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->owner = g_strdup_printf("%s:%p", CHALK_OWNER, (gpointer)self);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_NEW_GAME, self->owner,
		                         on_new_game, self, NULL, 0);
	}
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_CHALK_SAVE_SECTION, LF_SAVE_VERSION_CHALK,
		                              section_save, section_load, g_object_ref(self), g_object_unref);
	return self;
}

LfChalk *
lf_chalk_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return (LfChalk *)g_object_get_data(G_OBJECT(session), CHALK_DATA_KEY);
}

void
lf_chalk_add_to_stock(
	LfSession        *session,
	LfItemCollection *stock,
	gint              building_type
){
	LfChalk *self;
	g_autoptr(LfItem) item = NULL;
	g_autoptr(GError) error = NULL;

	g_return_if_fail(stock == NULL || LF_IS_ITEM_COLLECTION(stock));

	if (session == NULL || stock == NULL || building_type != LF_BUILDING_TYPE_GENERAL_STORE)
		return;
	self = lf_chalk_get_for_session(session);
	if (self == NULL || !option_on(self))
		return;
	if (!ensure_table(self, &error))
		return;
	item = lf_item_new(self->table, LF_ITEM_GROUP_MISC_ITEMS, 0, &error);
	if (item == NULL) {
		g_debug("chalk: stock item was not built (%s)",
		        error != NULL ? error->message : "no item");
		return;
	}
	lf_item_collection_add(stock, item);
}

LfItem *
lf_chalk_make_item(
	LfChalk  *self,
	GError  **error
){
	g_return_val_if_fail(LF_IS_CHALK(self), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (!ensure_table(self, error))
		return NULL;
	return lf_item_new(self->table, LF_ITEM_GROUP_MISC_ITEMS, 0, error);
}

gboolean
lf_chalk_place(
	LfSession  *session,
	GError    **error
){
	LfChalk *self;
	LfWorld *world;
	LfCollisionWorld *collision;
	LfCollisionHit hit;
	g_autofree gchar *key = NULL;
	GArray *marks;
	gfloat feet[3];
	gfloat origin[3];
	gfloat down[3];
	ChalkMark mark;
	guint i;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	self = lf_chalk_get_for_session(session);
	if (self == NULL || !option_on(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "chalk: items.chalk is off");
		return FALSE;
	}
	if (!in_dungeon(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "chalk: marks belong on a dungeon floor");
		return FALSE;
	}
	if (!carrying_chalk(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "chalk: you are not carrying chalk");
		return FALSE;
	}
	key = space_key(self);
	if (key == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "chalk: the space has no key");
		return FALSE;
	}
	lf_session_get_player_position(session, feet);
	memset(&mark, 0, sizeof(mark));
	mark.x = feet[0];
	mark.y = feet[1];
	mark.z = feet[2];
	mark.ny = 1.0;
	world = lf_session_get_world(session);
	collision = world != NULL ? lf_world_get_collision(world) : NULL;
	origin[0] = feet[0];
	origin[1] = feet[1];
	origin[2] = feet[2];
	down[0] = 0.0f;
	down[1] = -1.0f;
	down[2] = 0.0f;
	if (collision != NULL &&
	    lf_collision_world_raycast(collision, origin, down, CHALK_RAY, &hit)) {
		mark.x = hit.position[0];
		mark.y = hit.position[1];
		mark.z = hit.position[2];
		mark.nx = hit.normal[0];
		mark.ny = hit.normal[1];
		mark.nz = hit.normal[2];
	}
	face_up(&mark.nx, &mark.ny, &mark.nz);
	marks = marks_for(self, key, TRUE);
	for (i = 0; i < marks->len; i++) {
		ChalkMark *old;

		old = &g_array_index(marks, ChalkMark, i);
		if (mark_distance(old, mark.x, mark.y, mark.z) <= LF_CHALK_CYCLE_RADIUS) {
			old->icon = (old->icon + 1) % LF_CHALK_ICON_COUNT;
			old->nx = mark.nx;
			old->ny = mark.ny;
			old->nz = mark.nz;
			return TRUE;
		}
	}
	g_array_append_val(marks, mark);
	return TRUE;
}

gboolean
lf_chalk_remove(LfSession *session)
{
	LfChalk *self;
	g_autofree gchar *key = NULL;
	GArray *marks;
	gfloat feet[3];
	gint i;
	gboolean removed;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);

	self = lf_chalk_get_for_session(session);
	if (self == NULL || !option_on(self) || !in_dungeon(self))
		return FALSE;
	key = space_key(self);
	if (key == NULL)
		return FALSE;
	marks = marks_for(self, key, FALSE);
	if (marks == NULL)
		return FALSE;
	lf_session_get_player_position(session, feet);
	removed = FALSE;
	for (i = (gint)marks->len - 1; i >= 0; i--) {
		ChalkMark *mark;

		mark = &g_array_index(marks, ChalkMark, i);
		if (mark_distance(mark, feet[0], feet[1], feet[2]) <= LF_CHALK_REMOVE_RADIUS) {
			g_array_remove_index(marks, (guint)i);
			removed = TRUE;
		}
	}
	return removed;
}

guint
lf_chalk_get_count(LfChalk *self)
{
	g_autofree gchar *key = NULL;
	GArray *marks;

	g_return_val_if_fail(LF_IS_CHALK(self), 0);

	key = space_key(self);
	if (key == NULL)
		return 0;
	marks = marks_for(self, key, FALSE);
	if (marks == NULL)
		return 0;
	return marks->len;
}

gboolean
lf_chalk_get_mark(
	LfChalk *self,
	guint    index,
	gdouble  xyz[3],
	gdouble  normal[3],
	gint    *icon
){
	g_autofree gchar *key = NULL;
	GArray *marks;
	ChalkMark *mark;

	g_return_val_if_fail(LF_IS_CHALK(self), FALSE);

	key = space_key(self);
	if (key == NULL)
		return FALSE;
	marks = marks_for(self, key, FALSE);
	if (marks == NULL || index >= marks->len)
		return FALSE;
	mark = &g_array_index(marks, ChalkMark, index);
	if (xyz != NULL) {
		xyz[0] = mark->x;
		xyz[1] = mark->y;
		xyz[2] = mark->z;
	}
	if (normal != NULL) {
		normal[0] = mark->nx;
		normal[1] = mark->ny;
		normal[2] = mark->nz;
	}
	if (icon != NULL)
		*icon = mark->icon;
	return TRUE;
}

void
lf_chalk_append_automap_marks(
	LfChalk *self,
	GArray  *marks
){
	g_autofree gchar *key = NULL;
	GArray *ours;
	guint i;

	g_return_if_fail(self == NULL || LF_IS_CHALK(self));

	if (self == NULL || marks == NULL)
		return;
	key = space_key(self);
	if (key == NULL)
		return;
	ours = marks_for(self, key, FALSE);
	if (ours == NULL)
		return;
	for (i = 0; i < ours->len; i++) {
		ChalkMark *mark;
		gfloat point[3];

		mark = &g_array_index(ours, ChalkMark, i);
		point[0] = (gfloat)mark->x;
		point[1] = (gfloat)mark->y;
		point[2] = (gfloat)mark->z;
		g_array_append_vals(marks, point, 3);
	}
}
