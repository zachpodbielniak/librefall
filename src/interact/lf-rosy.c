/*
 * lf-rosy.c - Rosy's Resources custom activations
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The pack's DLL (no licence) registers four kinds of activation at
 * 3.2 m, which is LF_ACTIVATION_DEFAULT_DISTANCE.  This file is
 * librefall's own code from that behaviour.  Nothing from the DLL is
 * copied.  See docs/interact/rosy.org.
 *
 * Beds 41000..41002 and 42069..42086 open the rest window when the
 * player is grounded and not in the water, and no enemy is near.
 * Model 41120 plays the bundle's "Organ" clip and shows a line for
 * five seconds.  Models 69471 and 69472 teleport to the nearest
 * interior marker of editor flats 199.13 and 199.14.
 */

#include "librefall.h"
#include "entity/lf-progression-private.h"

#include <math.h>
#include <string.h>

#define ROSY_DATA_KEY   "lf-rosy"
#define ROSY_HOOK_OWNER "rosy"

/* the pack registers every activation at 3.2 m; economy's shelves run
 * first (priority 50) so a shop shelf is not taken for a bed */
#define ROSY_ACTIVATE_PRIORITY (60)

#define ROSY_ORGAN       (41120u)
#define ROSY_PRISON      (69471u)
#define ROSY_PRISON_EXIT (69472u)
#define ROSY_BED_CLASSIC_LO (41000u)
#define ROSY_BED_CLASSIC_HI (41002u)
#define ROSY_BED_LO      (42069u)
#define ROSY_BED_HI      (42086u)

/* a placement matches when the hit is inside its horizontal radius,
 * plus this slack, and within the taller of the radius and this band */
#define ROSY_SLACK       (0.15f)
#define ROSY_Y_BAND      (2.5f)

#define ROSY_ORGAN_VOLUME (0.5f)
#define ROSY_ORGAN_SECONDS (5.0)

#define ROSY_ENEMIES "Enemies are nearby; you cannot rest."
#define ROSY_NOWATER "You cannot rest now."
#define ROSY_TUNE    "You play a tune."
#define ROSY_NO_PRISON "No nearby prison marker found."
#define ROSY_NO_EXIT "No nearby prison exit marker found."

struct _LfRosy {
	GObject    parent_instance;

	LfSession *session;       /* weak */
	LfHookBus *hooks;         /* owned, nullable */
	gchar     *owner;

	gboolean   rest_pending;
	GBytes    *organ;         /* owned, nullable; waiting for the game */
	gchar     *organ_type;    /* owned with organ */
	gfloat     organ_volume;
};

G_DEFINE_FINAL_TYPE(LfRosy, lf_rosy, G_TYPE_OBJECT)

static gboolean
model_is_bed(guint32 id)
{
	if (id >= ROSY_BED_CLASSIC_LO && id <= ROSY_BED_CLASSIC_HI)
		return TRUE;
	return id >= ROSY_BED_LO && id <= ROSY_BED_HI;
}

static gboolean
model_is_rosy(guint32 id)
{
	return model_is_bed(id) || id == ROSY_ORGAN || id == ROSY_PRISON || id == ROSY_PRISON_EXIT;
}

/* the mounted Rosy bundle, or NULL (transfer full) */
static LfDfmod *
rosy_mod(LfSession *session)
{
	g_autoptr(GPtrArray) sources = NULL;
	LfVfs *vfs;
	guint i;

	vfs = lf_session_get_vfs(session);
	if (vfs == NULL)
		return NULL;
	sources = lf_vfs_get_sources(vfs);
	for (i = 0; i < sources->len; i++) {
		GObject *source;

		source = (GObject *)g_ptr_array_index(sources, i);
		if (LF_IS_DFMOD(source) && lf_dfmod_is_rosy(LF_DFMOD(source)))
			return (LfDfmod *)g_object_ref(source);
	}
	return NULL;
}

/*
 * find_placement:
 * The rosy model whose recorded bounds hold @point.  The smallest
 * radius wins, so a tight model beats one that happens to overlap it.
 */
static gboolean
find_placement(
	LfScene      *scene,
	const gfloat *point,
	guint32      *out_id
){
	gfloat best_radius;
	gboolean found;
	guint i;

	best_radius = G_MAXFLOAT;
	found = FALSE;
	for (i = 0; i < lf_scene_get_placement_count(scene); i++) {
		guint32 id;
		gfloat centre[3];
		gfloat radius;
		gfloat dx;
		gfloat dz;
		gfloat dy;
		gfloat horiz;
		gfloat yband;

		if (!lf_scene_get_placement(scene, i, &id, centre, &radius))
			continue;
		if (!model_is_rosy(id))
			continue;
		dx = point[0] - centre[0];
		dz = point[2] - centre[2];
		dy = point[1] - centre[1];
		horiz = sqrtf(dx * dx + dz * dz);
		yband = radius > ROSY_Y_BAND ? radius : ROSY_Y_BAND;
		if (horiz > radius + ROSY_SLACK || fabsf(dy) > yband + ROSY_SLACK)
			continue;
		if (!found || radius < best_radius) {
			found = TRUE;
			best_radius = radius;
			*out_id = id;
		}
	}
	return found;
}

static gfloat
dist3(
	const gfloat *a,
	const gfloat *b
){
	gfloat dx;
	gfloat dy;
	gfloat dz;

	dx = a[0] - b[0];
	dy = a[1] - b[1];
	dz = a[2] - b[2];
	return sqrtf(dx * dx + dy * dy + dz * dz);
}

/* lf_dfmod_load_bytes already turned the bank into a file; sniff which */
static const gchar *
sniff_audio(GBytes *bytes)
{
	const guint8 *p;
	gsize n;

	p = (const guint8 *)g_bytes_get_data(bytes, &n);
	if (n >= 4 && memcmp(p, "RIFF", 4) == 0)
		return ".wav";
	if (n >= 4 && memcmp(p, "OggS", 4) == 0)
		return ".ogg";
	return ".mp3";
}

/*
 * activate_bed:
 * Enemies, then water or ungrounded, then the rest window.  Other
 * refusals (a room not rented, a curse, a crime) stay inside the rest
 * window, because starting a rest to probe them would rest.
 */
static gboolean
activate_bed(
	LfRosy    *self,
	LfSession *session
){
	LfPlayerMotor *motor;

	if (lf_progression_enemy_near(session, LF_REST_ENEMY_RANGE)) {
		lf_session_post_message(session, ROSY_ENEMIES);
		return TRUE;
	}
	motor = lf_session_get_player_motor(session);
	if (motor == NULL || !lf_player_motor_is_grounded(motor) ||
	    lf_player_motor_get_on_water_tile(motor) ||
	    lf_player_motor_get_water_depth(motor) >= LF_WATER_DEPTH_SWIMMING) {
		lf_session_post_message(session, ROSY_NOWATER);
		return TRUE;
	}
	self->rest_pending = TRUE;
	return TRUE;
}

/* the AudioClip named Organ; missing consumes the click with no line */
static gboolean
activate_organ(
	LfRosy    *self,
	LfSession *session,
	LfDfmod   *mod
){
	GPtrArray *assets;
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) bytes = NULL;
	guint i;

	assets = lf_dfmod_get_assets(mod);
	for (i = 0; assets != NULL && i < assets->len; i++) {
		LfDfmodAsset *asset;

		asset = (LfDfmodAsset *)g_ptr_array_index(assets, i);
		if (lf_dfmod_asset_get_kind(asset) != LF_DFMOD_ASSET_AUDIO)
			continue;
		if (g_ascii_strcasecmp(lf_dfmod_asset_get_name(asset), "Organ") != 0)
			continue;
		bytes = lf_dfmod_load_bytes(mod, asset, &error);
		break;
	}
	if (bytes == NULL) {
		g_debug("Missing organ effect");
		return TRUE;
	}
	g_clear_pointer(&self->organ, g_bytes_unref);
	g_clear_pointer(&self->organ_type, g_free);
	self->organ_type = g_strdup(sniff_audio(bytes));
	self->organ = g_steal_pointer(&bytes);
	self->organ_volume = ROSY_ORGAN_VOLUME;
	lf_session_post_message_for(session, ROSY_TUNE, ROSY_ORGAN_SECONDS);
	return TRUE;
}

/* nearest marker of @kind to the player's feet; FALSE when there is none */
static gboolean
nearest_marker(
	LfScene       *scene,
	LfSceneMarker  kind,
	const gfloat  *from,
	gfloat        *out
){
	gfloat best;
	gboolean found;
	guint n;
	guint i;

	best = G_MAXFLOAT;
	found = FALSE;
	n = lf_scene_get_marker_count(scene, kind);
	for (i = 0; i < n; i++) {
		gfloat at[3];
		gfloat d;

		if (!lf_scene_get_marker(scene, kind, i, at))
			continue;
		d = dist3(from, at);
		if (!found || d < best) {
			found = TRUE;
			best = d;
			out[0] = at[0];
			out[1] = at[1];
			out[2] = at[2];
		}
	}
	return found;
}

/*
 * activate_prison:
 * Only inside a building.  The feet move to the marker; the motor
 * clears the fall, and there is no extra offset.
 */
static gboolean
activate_prison(
	LfSession *session,
	guint32    model
){
	LfWorld *world;
	LfScene *scene;
	LfPlayerMotor *motor;
	LfSceneMarker kind;
	gfloat feet[3];
	gfloat at[3];

	world = lf_session_get_world(session);
	if (world == NULL || !lf_world_get_interior(world, NULL, NULL)) {
		g_debug("Player is not inside a building.");
		return TRUE;
	}
	scene = lf_world_get_scene(world);
	motor = lf_session_get_player_motor(session);
	if (scene == NULL || motor == NULL)
		return TRUE;
	kind = model == ROSY_PRISON_EXIT ? LF_SCENE_MARKER_PRISON_EXIT : LF_SCENE_MARKER_PRISON;
	lf_session_get_player_position(session, feet);
	if (!nearest_marker(scene, kind, feet, at)) {
		lf_session_post_message(session, model == ROSY_PRISON_EXIT ? ROSY_NO_EXIT : ROSY_NO_PRISON);
		return TRUE;
	}
	lf_player_motor_set_position(motor, at);
	return TRUE;
}

static gboolean
on_activate(
	LfHookEvent *event,
	gpointer     user_data
){
	LfRosy *self;
	LfSession *session;
	LfWorld *world;
	LfScene *scene;
	g_autoptr(LfDfmod) mod = NULL;
	gfloat point[3];
	guint32 model;
	gdouble distance;

	/*
	 * Zero is not a rosy model.  gcc 13 -O2 (the AppImage's Ubuntu 24.04
	 * compiler) inlines activate_prison and then cannot see that
	 * find_placement stored model, so -Werror=maybe-uninitialized fails
	 * the release build.  gcc 16 does not warn.
	 */
	model = 0;

	self = LF_ROSY(user_data);
	session = self->session;
	if (session == NULL)
		return FALSE;
	if (!lf_hook_event_get_boolean(event, "hit", FALSE))
		return FALSE;
	if (lf_hook_event_get_int(event, "load-id", -1) != -1)
		return FALSE;
	distance = lf_hook_event_get_double(event, "distance", 1e9);
	if (distance > (gdouble)LF_ACTIVATION_DEFAULT_DISTANCE)
		return FALSE;
	mod = rosy_mod(session);
	if (mod == NULL)
		return FALSE;
	world = lf_session_get_world(session);
	scene = world != NULL ? lf_world_get_scene(world) : NULL;
	if (scene == NULL)
		return FALSE;
	point[0] = (gfloat)lf_hook_event_get_double(event, "x", 0.0);
	point[1] = (gfloat)lf_hook_event_get_double(event, "y", 0.0);
	point[2] = (gfloat)lf_hook_event_get_double(event, "z", 0.0);
	if (!find_placement(scene, point, &model))
		return FALSE;
	if (model_is_bed(model))
		return activate_bed(self, session);
	if (model == ROSY_ORGAN)
		return activate_organ(self, session, mod);
	return activate_prison(session, model);
}

static LfRosy *
lf_rosy_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return (LfRosy *)g_object_get_data(G_OBJECT(session), ROSY_DATA_KEY);
}

static void
lf_rosy_dispose(GObject *object)
{
	LfRosy *self;

	self = LF_ROSY(object);
	if (self->hooks != NULL && self->owner != NULL)
		lf_hook_bus_disconnect_owner(self->hooks, self->owner);
	g_clear_object(&self->hooks);
	g_clear_pointer(&self->organ, g_bytes_unref);
	g_clear_pointer(&self->organ_type, g_free);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	G_OBJECT_CLASS(lf_rosy_parent_class)->dispose(object);
}

static void
lf_rosy_finalize(GObject *object)
{
	LfRosy *self;

	self = LF_ROSY(object);
	g_free(self->owner);
	G_OBJECT_CLASS(lf_rosy_parent_class)->finalize(object);
}

static void
lf_rosy_class_init(LfRosyClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_rosy_dispose;
	object_class->finalize = lf_rosy_finalize;
}

static void
lf_rosy_init(LfRosy *self)
{
	(void)self;
}

LfRosy *
lf_rosy_attach(LfSession *session)
{
	LfRosy *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_rosy_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfRosy *)g_object_new(LF_TYPE_ROSY, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), ROSY_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->owner = g_strdup_printf("%s:%p", ROSY_HOOK_OWNER, (gpointer)self);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_ACTIVATE, self->owner, on_activate, self,
		                         NULL, ROSY_ACTIVATE_PRIORITY);
	}
	return self;
}

gboolean
lf_rosy_take_rest_window(LfSession *session)
{
	LfRosy *self;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);

	self = lf_rosy_get_for_session(session);
	if (self == NULL || !self->rest_pending)
		return FALSE;
	self->rest_pending = FALSE;
	return TRUE;
}

gboolean
lf_rosy_take_organ(
	LfSession *session,
	GBytes   **bytes,
	gchar    **file_type,
	gfloat    *volume
){
	LfRosy *self;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(bytes != NULL && file_type != NULL && volume != NULL, FALSE);

	self = lf_rosy_get_for_session(session);
	if (self == NULL || self->organ == NULL)
		return FALSE;
	*bytes = g_steal_pointer(&self->organ);
	*file_type = g_steal_pointer(&self->organ_type);
	*volume = self->organ_volume;
	self->organ_volume = 0.0f;
	return TRUE;
}
