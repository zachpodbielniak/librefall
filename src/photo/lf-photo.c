/*
 * lf-photo.c - photo mode over a session
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * See lf-photo.h and docs/photo/00_index.org.  The panel's rows are a
 * table of small functions below (value text, step, activate); the
 * window glue draws what they say.
 */

#include "librefall.h"
#include "physics/lf-physics-private.h"

#include <errno.h>
#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <yaml-glib.h>

#define CHOICES_FILE         "photo.yaml"
#define CHOICES_FILE_VERSION (1)
#define PHOTO_DATA_KEY "lf-photo"

/* what a panel step changes */
#define STEP_FOV      (5.0f)
#define STEP_ROLL     (5.0f)
#define STEP_EV       (0.25f)
#define STEP_UNIT     (0.05f)
#define STEP_HOURS    (0.5f)
#define STEP_FAST     (4.0f)
#define FOV_MIN       (20.0f)
#define FOV_MAX       (110.0f)
#define ROLL_LIMIT    (90.0f)

/* the move and look speeds of the photo camera */
#define CAMERA_SPEED  (6.0f)

/* the f-stops the aperture row steps through */
static const gfloat f_stops[] = { 1.4f, 2.0f, 2.8f, 4.0f, 5.6f, 8.0f, 11.0f, 16.0f, 22.0f };

/* the self timer's choices and the supersampling choices */
static const gfloat timer_choices[] = { 0.0f, 3.0f, 5.0f, 10.0f };
static const guint scale_choices[] = { 1, 2, 4 };

/* the lookup table row: none, then M14's built-in looks */
static const gchar * const lut_labels[] = {
	"None", "Dawn", "Day", "Dusk", "Night", "Rain", "Snow", "Fog", "Dungeon"
};

/* the weathers photo mode offers: every LfWeatherType's nick */
static const gchar * const weather_ids[] = {
	"sunny", "cloudy", "overcast", "fog", "rain", "thunder", "snow", NULL
};

G_DEFINE_ENUM_TYPE(LfPhotoRow, lf_photo_row,
	G_DEFINE_ENUM_VALUE(LF_PHOTO_ROW_CAMERA, "camera"),
	G_DEFINE_ENUM_VALUE(LF_PHOTO_ROW_FOV, "fov"),
	G_DEFINE_ENUM_VALUE(LF_PHOTO_ROW_ROLL, "roll"),
	G_DEFINE_ENUM_VALUE(LF_PHOTO_ROW_DOF, "dof"),
	G_DEFINE_ENUM_VALUE(LF_PHOTO_ROW_FOCUS, "focus"),
	G_DEFINE_ENUM_VALUE(LF_PHOTO_ROW_APERTURE, "aperture"),
	G_DEFINE_ENUM_VALUE(LF_PHOTO_ROW_PRESET, "preset"),
	G_DEFINE_ENUM_VALUE(LF_PHOTO_ROW_EXPOSURE, "exposure"),
	G_DEFINE_ENUM_VALUE(LF_PHOTO_ROW_CONTRAST, "contrast"),
	G_DEFINE_ENUM_VALUE(LF_PHOTO_ROW_SATURATION, "saturation"),
	G_DEFINE_ENUM_VALUE(LF_PHOTO_ROW_VIGNETTE, "vignette"),
	G_DEFINE_ENUM_VALUE(LF_PHOTO_ROW_GRAIN, "grain"),
	G_DEFINE_ENUM_VALUE(LF_PHOTO_ROW_LUT, "lut"),
	G_DEFINE_ENUM_VALUE(LF_PHOTO_ROW_TIME, "time"),
	G_DEFINE_ENUM_VALUE(LF_PHOTO_ROW_WEATHER, "weather"),
	G_DEFINE_ENUM_VALUE(LF_PHOTO_ROW_FRAME, "frame"),
	G_DEFINE_ENUM_VALUE(LF_PHOTO_ROW_GRID, "grid"),
	G_DEFINE_ENUM_VALUE(LF_PHOTO_ROW_HUD, "hud"),
	G_DEFINE_ENUM_VALUE(LF_PHOTO_ROW_SCALE, "scale"),
	G_DEFINE_ENUM_VALUE(LF_PHOTO_ROW_TIMER, "timer"),
	G_DEFINE_ENUM_VALUE(LF_PHOTO_ROW_RESET, "reset"),
	G_DEFINE_ENUM_VALUE(LF_PHOTO_ROW_SHOOT, "shoot"),
	G_DEFINE_ENUM_VALUE(LF_PHOTO_ROW_EXIT, "exit"),
	G_DEFINE_ENUM_VALUE(LF_PHOTO_ROW_POSE, "pose"))

struct _LfPhoto {
	GObject       parent_instance;

	LfConfig     *config;          /* owned, nullable */
	LfSession    *session;         /* weak, nullable */
	LrgPhotoMode *mode;            /* owned */

	gboolean      can_freeze;      /* the online seam */
	gboolean      frozen;          /* the world is held */
	gboolean      hud_hidden;
	gboolean      exiting;         /* lf_photo_exit() is running */

	/* what the panel changed in the world, to put back */
	gdouble       time_shift;      /* seconds added to the clock */
	gboolean      weather_saved;
	LfWeatherType saved_weather;

	guint         lut_index;
	LrgColorLut  *luts[LF_LOOK_LUT_COUNT];
	LfBodyPose    pose;            /* the third-person body's pose while photo mode runs (gaps) */

	/* M21 integration: the look, lens and frame of the last time, read from the profile's photo.yaml on the first entering
	 * of a run and written on every leaving */
	gboolean      choices_loaded;
	gchar        *choices_file;    /* NULL: nothing kept */

	gdouble       flash;
	gchar        *message;
	gchar        *last_path;       /* gaps: the last photo as written (PNG, JPEG or WebP) */
};

static void lf_photo_host_init(LrgPhotoHostInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfPhoto, lf_photo, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LRG_TYPE_PHOTO_HOST, lf_photo_host_init))

/* --- small helpers --- */

static void
set_message(
	LfPhoto     *self,
	const gchar *text
){
	g_free(self->message);
	self->message = g_strdup(text);
}

static gboolean
config_bool(
	LfPhoto     *self,
	const gchar *name,
	gboolean     fallback
){
	gboolean value;

	if (self->config == NULL)
		return fallback;
	value = fallback;
	g_object_get(self->config, name, &value, NULL);
	return value;
}

static gdouble
config_double(
	LfPhoto     *self,
	const gchar *name,
	gdouble      fallback
){
	gdouble value;

	if (self->config == NULL)
		return fallback;
	value = fallback;
	g_object_get(self->config, name, &value, NULL);
	return value;
}

/* the world clock, or NULL without a session */
static LfWorldTime *
clock_of(LfPhoto *self)
{
	return self->session != NULL ? lf_session_get_world_time(self->session) : NULL;
}

/* the hour of the day as a fraction (0 .. 24) */
static gdouble
hour_fraction(LfWorldTime *clock)
{
	return (gdouble)lf_world_time_get_hour(clock) + (gdouble)lf_world_time_get_minute(clock) / 60.0 +
	       lf_world_time_get_second(clock) / 3600.0;
}

/* --- the host --- */

static gboolean
host_freeze_world(
	LrgPhotoHost *host,
	gboolean      freeze
){
	LfPhoto *self;

	self = LF_PHOTO(host);
	if (!freeze) {
		self->frozen = FALSE;
		return FALSE;
	}
	/* an online world cannot stop for one player; the option can say no too */
	if (!self->can_freeze || !config_bool(self, "photo-freeze-world", TRUE)) {
		self->frozen = FALSE;
		return FALSE;
	}
	self->frozen = TRUE;
	return TRUE;
}

static void
host_set_hud_visible(
	LrgPhotoHost *host,
	gboolean      visible
){
	LF_PHOTO(host)->hud_hidden = !visible;
}

static gboolean
host_get_time_of_day(
	LrgPhotoHost *host,
	gfloat       *hour
){
	LfWorldTime *clock;

	clock = clock_of(LF_PHOTO(host));
	if (clock == NULL)
		return FALSE;
	*hour = (gfloat)hour_fraction(clock);
	return TRUE;
}

/*
 * The hour is set by moving the clock within the same day, so no day or
 * month rolls and the milestones (dawn, dusk) are not reported (from_seconds
 * restarts the change tracking); the shift is remembered and taken back on
 * exit even if the clock ran on in the meantime.
 */
static void
host_set_time_of_day(
	LrgPhotoHost *host,
	gfloat        hour
){
	LfPhoto *self;
	LfWorldTime *clock;
	gdouble diff;

	self = LF_PHOTO(host);
	clock = clock_of(self);
	if (clock == NULL)
		return;
	diff = ((gdouble)hour - hour_fraction(clock)) * 3600.0;
	lf_world_time_from_seconds(clock, (guint64)((gdouble)lf_world_time_to_seconds(clock) + diff + 0.5));
	self->time_shift += diff;
}

static void
host_clear_time_of_day(LrgPhotoHost *host)
{
	LfPhoto *self;
	LfWorldTime *clock;
	gdouble seconds;

	self = LF_PHOTO(host);
	clock = clock_of(self);
	if (clock == NULL || self->time_shift == 0.0) {
		self->time_shift = 0.0;
		return;
	}
	seconds = (gdouble)lf_world_time_to_seconds(clock) - self->time_shift;
	lf_world_time_from_seconds(clock, (guint64)MAX(seconds, 0.0));
	self->time_shift = 0.0;
}

static LfWeather *
weather_of(LfPhoto *self)
{
	return self->session != NULL ? lf_weather_get_for_session(self->session) : NULL;
}

static const gchar *
host_get_weather(LrgPhotoHost *host)
{
	LfWeather *weather;

	weather = weather_of(LF_PHOTO(host));
	if (weather == NULL)
		return NULL;
	return lf_enum_to_nick(LF_TYPE_WEATHER_TYPE, (gint)lf_weather_get_weather(weather));
}

static const gchar * const *
host_list_weathers(LrgPhotoHost *host)
{
	return weather_of(LF_PHOTO(host)) != NULL ? weather_ids : NULL;
}

/* the weather is held so the daily roll and the pixel's climate leave it alone */
static void
host_set_weather(
	LrgPhotoHost *host,
	const gchar  *id
){
	LfPhoto *self;
	LfWeather *weather;
	gint value;

	self = LF_PHOTO(host);
	weather = weather_of(self);
	if (weather == NULL || !lf_enum_from_nick(LF_TYPE_WEATHER_TYPE, id, &value))
		return;
	if (!self->weather_saved) {
		self->saved_weather = lf_weather_get_weather(weather);
		self->weather_saved = TRUE;
	}
	lf_weather_set_held(weather, TRUE);
	lf_weather_set_weather(weather, (LfWeatherType)value, NULL);
}

static void
host_clear_weather(LrgPhotoHost *host)
{
	LfPhoto *self;
	LfWeather *weather;

	self = LF_PHOTO(host);
	weather = weather_of(self);
	if (weather == NULL || !self->weather_saved)
		return;
	lf_weather_set_held(weather, FALSE);
	lf_weather_set_weather(weather, self->saved_weather, NULL);
	self->weather_saved = FALSE;
}

static gboolean
host_get_anchor(
	LrgPhotoHost *host,
	gfloat       *xyz
){
	LfPhoto *self;
	LfPlayerMotor *motor;

	self = LF_PHOTO(host);
	motor = self->session != NULL ? lf_session_get_player_motor(self->session) : NULL;
	if (motor == NULL)
		return FALSE;
	/* the player's chest, not the feet */
	lf_player_motor_get_position(motor, xyz);
	xyz[1] += lf_player_motor_get_height(motor) * 0.7f;
	return TRUE;
}

static void
host_describe(
	LrgPhotoHost *host,
	GHashTable   *metadata
){
	LfPhoto *self;
	LfWorldTime *clock;
	LfWorld *world;

	self = LF_PHOTO(host);
	g_hash_table_replace(metadata, g_strdup("Game"), g_strdup("librefall " LF_VERSION_STRING));
	clock = clock_of(self);
	if (clock != NULL)
		g_hash_table_replace(metadata, g_strdup("World.Date"),
		                     g_strdup_printf("3E %d-%02d-%02d %02d:%02d", lf_world_time_get_year(clock),
		                                     lf_world_time_get_month(clock) + 1,
		                                     lf_world_time_get_day(clock) + 1,
		                                     lf_world_time_get_hour(clock),
		                                     lf_world_time_get_minute(clock)));
	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	if (world != NULL)
		g_hash_table_replace(metadata, g_strdup("World.Space"),
		                     g_strdup(lf_enum_to_nick(LF_TYPE_SPACE, (gint)lf_world_get_space(world))));
}

static void
lf_photo_host_init(LrgPhotoHostInterface *iface)
{
	iface->freeze_world = host_freeze_world;
	iface->set_hud_visible = host_set_hud_visible;
	iface->get_time_of_day = host_get_time_of_day;
	iface->set_time_of_day = host_set_time_of_day;
	iface->clear_time_of_day = host_clear_time_of_day;
	iface->get_weather = host_get_weather;
	iface->list_weathers = host_list_weathers;
	iface->set_weather = host_set_weather;
	iface->clear_weather = host_clear_weather;
	iface->get_anchor = host_get_anchor;
	iface->describe = host_describe;
}

/* --- the camera's collision query --- */

/*
 * A sweep from @from to @to against the session's collision world (what
 * the third-person spring arm uses): blocked where the ray hits solid
 * geometry, the camera stopping a radius short of it.
 */
static gboolean
camera_probe(
	const gfloat *from,
	const gfloat *to,
	gfloat        radius,
	gfloat       *out,
	gpointer      user_data
){
	LfPhoto *self;
	LfCollisionWorld *world;
	LfCollisionHit hit;
	gfloat dir[3];
	gfloat length;
	gfloat stop;

	self = LF_PHOTO(user_data);
	if (self->session == NULL || lf_session_get_world(self->session) == NULL)
		return FALSE;
	world = lf_world_get_collision(lf_session_get_world(self->session));
	if (world == NULL)
		return FALSE;
	dir[0] = to[0] - from[0];
	dir[1] = to[1] - from[1];
	dir[2] = to[2] - from[2];
	length = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
	if (length < 1e-4f)
		return FALSE;
	dir[0] /= length;
	dir[1] /= length;
	dir[2] /= length;
	if (!lf_collision_world_raycast_solid(world, from, dir, length + radius, &hit))
		return FALSE;
	stop = MAX(hit.distance - radius, 0.0f);
	if (stop >= length)
		return FALSE;
	out[0] = from[0] + dir[0] * stop;
	out[1] = from[1] + dir[1] * stop;
	out[2] = from[2] + dir[2] * stop;
	return TRUE;
}

/* --- construction --- */

static void
lf_photo_dispose(GObject *object)
{
	LfPhoto *self;
	guint i;

	self = LF_PHOTO(object);
	/* a photo mode dropped while entered gives the world back */
	if (self->mode != NULL && lrg_photo_mode_is_active(self->mode))
		lf_photo_exit(self);
	if (self->session != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
	self->session = NULL;
	g_clear_object(&self->mode);
	g_clear_object(&self->config);
	for (i = 0; i < LF_LOOK_LUT_COUNT; i++)
		g_clear_pointer(&self->luts[i], lrg_color_lut_unref);
	G_OBJECT_CLASS(lf_photo_parent_class)->dispose(object);
}

static void
lf_photo_finalize(GObject *object)
{
	g_free(LF_PHOTO(object)->message);
	g_free(LF_PHOTO(object)->last_path);
	g_free(LF_PHOTO(object)->choices_file);
	G_OBJECT_CLASS(lf_photo_parent_class)->finalize(object);
}

static void
lf_photo_class_init(LfPhotoClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_photo_dispose;
	object_class->finalize = lf_photo_finalize;
}

static void
lf_photo_init(LfPhoto *self)
{
	self->can_freeze = TRUE;
	/* the process-wide default mode is a singleton other code may share;
	 * photo mode is per game, so it has an instance of its own */
	self->mode = (LrgPhotoMode *)g_object_new(LRG_TYPE_PHOTO_MODE, NULL);
	lrg_photo_mode_set_host(self->mode, LRG_PHOTO_HOST(self));
	lrg_photo_mode_set_filename_prefix(self->mode, LF_PHOTO_FILENAME_PREFIX);
	lrg_photo_mode_set_max_capture_side(self->mode, LF_PHOTO_MAX_CAPTURE_SIDE);
	lrg_photo_mode_set_extra_metadata(self->mode, "Software", "librefall " LF_VERSION_STRING);
}

LfPhoto *
lf_photo_new(LfConfig *config)
{
	LfPhoto *self;

	g_return_val_if_fail(config == NULL || LF_IS_CONFIG(config), NULL);

	self = (LfPhoto *)g_object_new(LF_TYPE_PHOTO, NULL);
	if (config != NULL)
		self->config = (LfConfig *)g_object_ref(config);
	lf_photo_apply_config(self);
	return self;
}

LfPhoto *
lf_photo_new_for_session(LfSession *session)
{
	LfPhoto *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_photo_get_for_session(session);
	if (self != NULL)
		return self;
	self = lf_photo_new(lf_session_get_config(session));
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	/* M21 integration: the panel's choices live in the active profile */
	self->choices_file = lf_profile_build_data_path(lf_profile_get_active(), CHOICES_FILE);
	g_object_set_data_full(G_OBJECT(session), PHOTO_DATA_KEY, self, g_object_unref);
	return self;
}

LfPhoto *
lf_photo_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return (LfPhoto *)g_object_get_data(G_OBJECT(session), PHOTO_DATA_KEY);
}

LrgPhotoMode *
lf_photo_get_mode(LfPhoto *self)
{
	g_return_val_if_fail(LF_IS_PHOTO(self), NULL);

	return self->mode;
}

/* --- options --- */

gchar *
lf_photo_default_directory(void)
{
	const gchar *pictures;

	pictures = g_get_user_special_dir(G_USER_DIRECTORY_PICTURES);
	if (pictures == NULL)
		return g_build_filename(g_get_home_dir(), "Pictures", "librefall", NULL);
	return g_build_filename(pictures, "librefall", NULL);
}

gchar *
lf_photo_get_directory(LfPhoto *self)
{
	g_autofree gchar *dir = NULL;

	g_return_val_if_fail(LF_IS_PHOTO(self), NULL);

	if (self->config != NULL)
		g_object_get(self->config, "photo-directory", &dir, NULL);
	/* a leading ~/ is the home directory; the stored option stays as written */
	if (dir != NULL && dir[0] != '\0')
		return lf_fs_expand_user_path(dir);
	return lf_photo_default_directory();
}

void
lf_photo_apply_config(LfPhoto *self)
{
	g_autofree gchar *dir = NULL;
	LrgPhotoCameraController *camera;
	gint scale;

	g_return_if_fail(LF_IS_PHOTO(self));

	dir = lf_photo_get_directory(self);
	lrg_photo_mode_set_screenshot_directory(self->mode, dir);
	scale = 2;
	if (self->config != NULL)
		g_object_get(self->config, "photo-capture-scale", &scale, NULL);
	lrg_photo_mode_set_capture_scale(self->mode, (guint)CLAMP(scale, 1, 4));
	lrg_photo_mode_set_timer_seconds(self->mode, (gfloat)config_double(self, "photo-timer", 0.0));
	lrg_photo_mode_set_pause_world(self->mode, self->can_freeze &&
	                               config_bool(self, "photo-freeze-world", TRUE));
	/* the grid is a preference of the preview; entered, the panel owns it */
	if (!lrg_photo_mode_is_active(self->mode))
		lrg_photo_mode_set_grid(self->mode, config_bool(self, "photo-grid", TRUE)
		                                        ? LRG_PHOTO_GRID_THIRDS : LRG_PHOTO_GRID_NONE);

	/* the camera's limits follow the options while entered */
	camera = lrg_photo_mode_get_camera_controller(self->mode);
	if (camera != NULL) {
		lrg_photo_camera_controller_set_max_distance(camera,
		                                             (gfloat)config_double(self, "photo-max-distance", 60.0));
		lrg_photo_camera_controller_set_collision_enabled(camera, config_bool(self, "photo-collision", TRUE));
	}
}

gboolean
lf_photo_get_can_freeze(LfPhoto *self)
{
	g_return_val_if_fail(LF_IS_PHOTO(self), TRUE);

	return self->can_freeze;
}

void
lf_photo_set_can_freeze(
	LfPhoto  *self,
	gboolean  can_freeze
){
	g_return_if_fail(LF_IS_PHOTO(self));

	self->can_freeze = !!can_freeze;
	lrg_photo_mode_set_pause_world(self->mode, self->can_freeze &&
	                               config_bool(self, "photo-freeze-world", TRUE));
}

gboolean
lf_photo_is_active(LfPhoto *self)
{
	g_return_val_if_fail(LF_IS_PHOTO(self), FALSE);

	return lrg_photo_mode_is_active(self->mode);
}

gboolean
lf_photo_is_frozen(LfPhoto *self)
{
	g_return_val_if_fail(LF_IS_PHOTO(self), FALSE);

	return self->frozen && lrg_photo_mode_is_active(self->mode);
}

gboolean
lf_photo_is_hud_hidden(LfPhoto *self)
{
	g_return_val_if_fail(LF_IS_PHOTO(self), FALSE);

	return self->hud_hidden && lrg_photo_mode_is_active(self->mode);
}

/* --- entering and leaving --- */

/* =========================================================================
 * M21 integration: the panel's choices kept between runs
 * ========================================================================= */


const gchar *
lf_photo_get_choices_file(LfPhoto *self)
{
	g_return_val_if_fail(LF_IS_PHOTO(self), NULL);

	return self->choices_file;
}

void
lf_photo_set_choices_file(
	LfPhoto     *self,
	const gchar *path
){
	g_return_if_fail(LF_IS_PHOTO(self));

	g_free(self->choices_file);
	self->choices_file = g_strdup(path);
	/* a new file is read on the next entering */
	self->choices_loaded = FALSE;
}

/* an enum member of @root by its nick, @fallback when missing or unknown */
static gint
choices_enum(
	YamlMapping *root,
	const gchar *key,
	GType        type,
	gint         fallback
){
	const gchar *nick;
	gint value;

	if (!yaml_mapping_has_member(root, key))
		return fallback;
	nick = yaml_mapping_get_string_member(root, key);
	if (nick == NULL || !lf_enum_from_nick(type, nick, &value))
		return fallback;
	return value;
}

/* a number of @root clamped to [@low, @high], @fallback when missing */
static gdouble
choices_double(
	YamlMapping *root,
	const gchar *key,
	gdouble      low,
	gdouble      high,
	gdouble      fallback
){
	gdouble value;

	if (!yaml_mapping_has_member(root, key))
		return fallback;
	value = yaml_mapping_get_double_member(root, key);
	if (!isfinite(value))
		return fallback;
	return CLAMP(value, low, high);
}

/*
 * load_choices:
 * Applies the profile's photo.yaml to the mode: the grade (the preset,
 * then exposure, contrast, saturation, vignette and grain), the colour
 * look, the lens (depth of field, focus, aperture) and the frame.  A
 * missing file changes nothing; a broken one is reported (a message, not
 * a warning: the user's file) and changes nothing.  Every value is
 * clamped.
 */
static void
load_choices(LfPhoto *self)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(YamlParser) parser = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	LrgPhotoLook *look;
	LrgPhotoDof *dof;
	YamlMapping *root;
	YamlNode *node;
	gsize length;

	path = g_strdup(self->choices_file);
	if (path == NULL || !g_file_get_contents(path, &text, &length, NULL))
		return;
	parser = yaml_parser_new();
	if (!yaml_parser_load_from_data(parser, text, (gssize)length, &error)) {
		g_message("photo mode: %s: %s", path, error->message);
		return;
	}
	node = yaml_parser_get_root(parser);
	if (node == NULL || yaml_node_get_node_type(node) != YAML_NODE_MAPPING) {
		g_message("photo mode: %s: not a mapping", path);
		return;
	}
	root = yaml_node_get_mapping(node);
	if (yaml_mapping_has_member(root, "version") &&
	    yaml_mapping_get_int_member(root, "version") != CHOICES_FILE_VERSION) {
		g_message("photo mode: %s: version %" G_GINT64_FORMAT " (expected %d)", path,
		          (gint64)yaml_mapping_get_int_member(root, "version"), CHOICES_FILE_VERSION);
		return;
	}

	/* the grade: the preset first, then the sliders the panel moved */
	look = lrg_photo_mode_get_look(self->mode);
	lrg_photo_look_apply_preset(look, (LrgPhotoPreset)choices_enum(root, "preset", LRG_TYPE_PHOTO_PRESET,
	                                                               (gint)lrg_photo_look_get_preset(look)));
	lrg_photo_look_set_exposure(look, (gfloat)choices_double(root, "exposure", -4.0, 4.0,
	                                                         lrg_photo_look_get_exposure(look)));
	lrg_photo_look_set_contrast(look, (gfloat)choices_double(root, "contrast", 0.0, 4.0,
	                                                         lrg_photo_look_get_contrast(look)));
	lrg_photo_look_set_saturation(look, (gfloat)choices_double(root, "saturation", 0.0, 4.0,
	                                                           lrg_photo_look_get_saturation(look)));
	lrg_photo_look_set_vignette(look, (gfloat)choices_double(root, "vignette", 0.0, 1.0,
	                                                         lrg_photo_look_get_vignette(look)));
	lrg_photo_look_set_grain(look, (gfloat)choices_double(root, "grain", 0.0, 1.0,
	                                                      lrg_photo_look_get_grain(look)));
	if (yaml_mapping_has_member(root, "lut"))
		lf_photo_set_lut_index(self, (guint)CLAMP(yaml_mapping_get_int_member(root, "lut"), 0,
		                                          (gint64)lf_photo_get_lut_count() - 1));

	/* the lens */
	dof = lrg_photo_mode_get_dof(self->mode);
	if (yaml_mapping_has_member(root, "depth-of-field"))
		lrg_photo_dof_set_enabled(dof, yaml_mapping_get_boolean_member(root, "depth-of-field"));
	lrg_photo_dof_set_focus_distance(dof, (gfloat)choices_double(root, "focus", 0.1, 1000.0,
	                                                             lrg_photo_dof_get_focus_distance(dof)));
	lrg_photo_dof_set_aperture(dof, (gfloat)choices_double(root, "aperture", 0.5, 64.0,
	                                                       lrg_photo_dof_get_aperture(dof)));

	/* the frame (the grid and the resolution are photo.grid and
	 * photo.capture-scale, options of their own) */
	lrg_photo_mode_set_frame(self->mode, (LrgPhotoFrame)choices_enum(root, "frame", LRG_TYPE_PHOTO_FRAME,
	                                                                 (gint)lrg_photo_mode_get_frame(self->mode)));
}

/*
 * save_choices:
 * Writes what load_choices() reads into the profile's photo.yaml.  A
 * failure is reported, never fatal: photo mode works without the file.
 */
static void
save_choices(LfPhoto *self)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(YamlMapping) root = NULL;
	g_autoptr(YamlNode) root_node = NULL;
	g_autoptr(YamlGenerator) generator = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *data = NULL;
	LrgPhotoLook *look;
	LrgPhotoDof *dof;
	gsize length;

	path = g_strdup(self->choices_file);
	if (path == NULL)
		return;
	look = lrg_photo_mode_get_look(self->mode);
	dof = lrg_photo_mode_get_dof(self->mode);
	root = yaml_mapping_new();
	yaml_mapping_set_int_member(root, "version", CHOICES_FILE_VERSION);
	yaml_mapping_set_string_member(root, "preset",
	                               lf_enum_to_nick(LRG_TYPE_PHOTO_PRESET, (gint)lrg_photo_look_get_preset(look)));
	yaml_mapping_set_double_member(root, "exposure", lrg_photo_look_get_exposure(look));
	yaml_mapping_set_double_member(root, "contrast", lrg_photo_look_get_contrast(look));
	yaml_mapping_set_double_member(root, "saturation", lrg_photo_look_get_saturation(look));
	yaml_mapping_set_double_member(root, "vignette", lrg_photo_look_get_vignette(look));
	yaml_mapping_set_double_member(root, "grain", lrg_photo_look_get_grain(look));
	yaml_mapping_set_int_member(root, "lut", (gint64)self->lut_index);
	yaml_mapping_set_boolean_member(root, "depth-of-field", lrg_photo_dof_get_enabled(dof));
	yaml_mapping_set_double_member(root, "focus", lrg_photo_dof_get_focus_distance(dof));
	yaml_mapping_set_double_member(root, "aperture", lrg_photo_dof_get_aperture(dof));
	yaml_mapping_set_string_member(root, "frame",
	                               lf_enum_to_nick(LRG_TYPE_PHOTO_FRAME, (gint)lrg_photo_mode_get_frame(self->mode)));
	root_node = yaml_node_new_mapping(root);
	generator = yaml_generator_new();
	yaml_generator_set_root(generator, root_node);
	data = yaml_generator_to_data(generator, &length, &error);
	dir = g_path_get_dirname(path);
	if (data == NULL || g_mkdir_with_parents(dir, 0700) != 0 ||
	    !g_file_set_contents(path, data, (gssize)length, error == NULL ? &error : NULL))
		g_warning("photo mode: cannot keep the panel's choices in %s: %s", path,
		          error != NULL ? error->message : g_strerror(errno));
}

gboolean
lf_photo_enter(
	LfPhoto      *self,
	LrgCamera3D  *camera,
	GError      **error
){
	LrgPhotoCameraController *controller;

	g_return_val_if_fail(LF_IS_PHOTO(self), FALSE);

	if (config_bool(self, "photo-hide-hud", TRUE) == FALSE)
		lrg_photo_mode_set_hud_visible(self->mode, TRUE);
	lf_photo_apply_config(self);
	if (!lrg_photo_mode_enter(self->mode, camera, error))
		return FALSE;

	/* the camera: its limits, its collision, the speeds the panel's hints say */
	controller = lrg_photo_mode_get_camera_controller(self->mode);
	lrg_photo_camera_controller_set_move_speed(controller, CAMERA_SPEED);
	lrg_photo_camera_controller_set_look_sensitivity(controller, 1.0f);
	lrg_photo_camera_controller_set_smoothing(controller, 0.82f);
	lrg_photo_camera_controller_set_collision_radius(controller, 0.4f);
	lrg_photo_camera_controller_set_collision_func(controller, camera_probe, self, NULL);
	lf_photo_apply_config(self);
	/* the HUD option (hide-hud off) is applied after the host hid it */
	if (config_bool(self, "photo-hide-hud", TRUE) == FALSE)
		lrg_photo_mode_set_hud_visible(self->mode, TRUE);
	/* M21 integration: the last run's choices, once per run (later
	 * enterings keep what the panel holds) */
	if (!self->choices_loaded) {
		self->choices_loaded = TRUE;
		load_choices(self);
	}
	self->flash = 0.0;
	set_message(self, NULL);
	return TRUE;
}

void
lf_photo_exit(LfPhoto *self)
{
	g_return_if_fail(LF_IS_PHOTO(self));

	if (self->exiting || !lrg_photo_mode_is_active(self->mode))
		return;
	self->exiting = TRUE;
	/* the mode's exit asks the host to undo what it did (time, weather,
	 * HUD, freeze); what only the panel changed is undone here */
	lrg_photo_mode_exit(self->mode);
	host_clear_time_of_day(LRG_PHOTO_HOST(self));
	host_clear_weather(LRG_PHOTO_HOST(self));
	self->frozen = FALSE;
	self->hud_hidden = FALSE;
	self->exiting = FALSE;
	self->pose = LF_BODY_POSE_STAND;
	/* M21 integration: the look, lens and frame are there again next
	 * time, also after a restart */
	save_choices(self);
}

void
lf_photo_update(
	LfPhoto *self,
	gdouble  delta
){
	g_return_if_fail(LF_IS_PHOTO(self));

	if (!isfinite(delta) || delta < 0.0)
		delta = 0.0;
	if (self->flash > 0.0)
		self->flash = MAX(self->flash - delta / 0.45, 0.0);
	if (lrg_photo_mode_is_active(self->mode))
		lrg_photo_mode_update(self->mode, (gfloat)delta);
}

gdouble
lf_photo_get_flash(LfPhoto *self)
{
	g_return_val_if_fail(LF_IS_PHOTO(self), 0.0);

	return self->flash;
}

const gchar *
lf_photo_get_last_path(LfPhoto *self)
{
	g_return_val_if_fail(LF_IS_PHOTO(self), NULL);

	return self->last_path;
}

const gchar *
lf_photo_get_message(LfPhoto *self)
{
	g_return_val_if_fail(LF_IS_PHOTO(self), NULL);

	return self->message;
}

/* --- capture --- */

gchar *
lf_photo_finish_capture(
	LfPhoto  *self,
	GrlImage *image,
	GError  **error
){
	g_autoptr(GError) local = NULL;
	gchar *path;

	g_return_val_if_fail(LF_IS_PHOTO(self), NULL);
	g_return_val_if_fail(GRL_IS_IMAGE(image), NULL);

	path = lrg_photo_mode_finish_capture(self->mode, image, FALSE, &local);
	if (path == NULL) {
		g_autofree gchar *line = g_strdup_printf("Photo not saved: %s", local->message);

		set_message(self, line);
		g_propagate_error(error, (GError *)g_steal_pointer(&local));
		return NULL;
	}
	/* gaps (G10): photo.format jpeg or webp: the PNG is turned into it,
	 * its text entries along; a build without the encoder keeps the PNG */
	{
		g_autoptr(GError) convert_error = NULL;
		gchar *converted;
		gint format;
		gint quality;

		format = LF_PHOTO_FORMAT_PNG;
		quality = 92;
		if (self->config != NULL)
			g_object_get(self->config, "photo-format", &format, "photo-quality", &quality, NULL);
		if (format != LF_PHOTO_FORMAT_PNG) {
			converted = lf_photo_export_convert(path, (LfPhotoFormat)format, quality, &convert_error);
			if (converted != NULL) {
				g_free(path);
				path = converted;
			} else {
				g_autofree gchar *line = g_strdup_printf("Saved %s (kept as PNG: %s)", path,
				                                         convert_error->message);

				g_warning("photo: %s", line);
				set_message(self, line);
				g_free(self->last_path);
				self->last_path = g_strdup(path);
				self->flash = 1.0;
				return path;
			}
		}
	}
	{
		g_autofree gchar *line = g_strdup_printf("Saved %s", path);

		set_message(self, line);
	}
	g_free(self->last_path);
	self->last_path = g_strdup(path);
	self->flash = 1.0;
	return path;
}

void
lf_photo_abort_capture(
	LfPhoto     *self,
	const gchar *why
){
	g_autofree gchar *line = NULL;

	g_return_if_fail(LF_IS_PHOTO(self));

	lrg_photo_mode_abort_capture(self->mode);
	line = g_strdup_printf("Photo not taken: %s", why != NULL ? why : "no picture");
	set_message(self, line);
}

/* --- the lookup table row --- */

guint
lf_photo_get_lut_count(void)
{
	return G_N_ELEMENTS(lut_labels);
}

const gchar *
lf_photo_get_lut_label(guint index)
{
	return index < G_N_ELEMENTS(lut_labels) ? lut_labels[index] : lut_labels[0];
}

guint
lf_photo_get_lut_index(LfPhoto *self)
{
	g_return_val_if_fail(LF_IS_PHOTO(self), 0);

	return self->lut_index;
}

void
lf_photo_set_lut_index(
	LfPhoto *self,
	guint    index
){
	LrgPhotoLook *look;

	g_return_if_fail(LF_IS_PHOTO(self));

	index %= G_N_ELEMENTS(lut_labels);
	look = lrg_photo_mode_get_look(self->mode);
	self->lut_index = index;
	if (index == 0) {
		lrg_photo_look_set_lut(look, NULL);
		return;
	}
	/* baked once, kept */
	if (self->luts[index - 1] == NULL)
		self->luts[index - 1] = lf_look_luts_get_builtin((LfLookLut)(index - 1));
	lrg_photo_look_set_lut(look, self->luts[index - 1]);
}

/* --- the pose (gaps) --- */

LfBodyPose
lf_photo_get_pose(LfPhoto *self)
{
	g_return_val_if_fail(LF_IS_PHOTO(self), LF_BODY_POSE_STAND);

	return lrg_photo_mode_is_active(self->mode) ? self->pose : LF_BODY_POSE_STAND;
}

void
lf_photo_set_pose(
	LfPhoto    *self,
	LfBodyPose  pose
){
	g_return_if_fail(LF_IS_PHOTO(self));

	self->pose = (guint)pose < LF_BODY_POSE_COUNT ? pose : LF_BODY_POSE_STAND;
}

/* --- the rows --- */

guint
lf_photo_list_rows(
	LfPhoto    *self,
	LfPhotoRow *out_rows
){
	/* the panel's order: the values' order, but the pose row (appended to
	 * the enum by the gaps pass G10) sits with the look rows after the
	 * weather */
	static const LfPhotoRow panel_order[LF_PHOTO_ROW_COUNT] = {
		LF_PHOTO_ROW_CAMERA, LF_PHOTO_ROW_FOV, LF_PHOTO_ROW_ROLL, LF_PHOTO_ROW_DOF,
		LF_PHOTO_ROW_FOCUS, LF_PHOTO_ROW_APERTURE, LF_PHOTO_ROW_PRESET,
		LF_PHOTO_ROW_EXPOSURE, LF_PHOTO_ROW_CONTRAST, LF_PHOTO_ROW_SATURATION,
		LF_PHOTO_ROW_VIGNETTE, LF_PHOTO_ROW_GRAIN, LF_PHOTO_ROW_LUT, LF_PHOTO_ROW_TIME,
		LF_PHOTO_ROW_WEATHER, LF_PHOTO_ROW_POSE, LF_PHOTO_ROW_FRAME, LF_PHOTO_ROW_GRID,
		LF_PHOTO_ROW_HUD, LF_PHOTO_ROW_SCALE, LF_PHOTO_ROW_TIMER, LF_PHOTO_ROW_RESET,
		LF_PHOTO_ROW_SHOOT, LF_PHOTO_ROW_EXIT
	};
	LrgPhotoMode *mode;
	gfloat hour;
	guint n;
	guint i;
	gint row;

	g_return_val_if_fail(LF_IS_PHOTO(self), 0);
	g_return_val_if_fail(out_rows != NULL, 0);

	mode = self->mode;
	n = 0;
	for (i = 0; i < G_N_ELEMENTS(panel_order); i++) {
		row = (gint)panel_order[i];
		switch ((LfPhotoRow)row) {
		case LF_PHOTO_ROW_FOCUS:
		case LF_PHOTO_ROW_APERTURE:
			if (!lrg_photo_dof_get_enabled(lrg_photo_mode_get_dof(mode)))
				continue;
			break;
		case LF_PHOTO_ROW_TIME:
			if (!lrg_photo_mode_get_time_of_day(mode, &hour))
				continue;
			break;
		case LF_PHOTO_ROW_WEATHER:
			if (lrg_photo_mode_list_weathers(mode) == NULL)
				continue;
			break;
		default:
			break;
		}
		out_rows[n++] = (LfPhotoRow)row;
	}
	return n;
}

const gchar *
lf_photo_row_get_label(LfPhotoRow row)
{
	switch (row) {
	case LF_PHOTO_ROW_CAMERA:     return "Camera";
	case LF_PHOTO_ROW_FOV:        return "Field of view";
	case LF_PHOTO_ROW_ROLL:       return "Roll";
	case LF_PHOTO_ROW_DOF:        return "Depth of field";
	case LF_PHOTO_ROW_FOCUS:      return "Focus distance";
	case LF_PHOTO_ROW_APERTURE:   return "Aperture";
	case LF_PHOTO_ROW_PRESET:     return "Grade";
	case LF_PHOTO_ROW_EXPOSURE:   return "Exposure";
	case LF_PHOTO_ROW_CONTRAST:   return "Contrast";
	case LF_PHOTO_ROW_SATURATION: return "Saturation";
	case LF_PHOTO_ROW_VIGNETTE:   return "Vignette";
	case LF_PHOTO_ROW_GRAIN:      return "Film grain";
	case LF_PHOTO_ROW_LUT:        return "Colour look";
	case LF_PHOTO_ROW_TIME:       return "Time of day";
	case LF_PHOTO_ROW_WEATHER:    return "Weather";
	case LF_PHOTO_ROW_POSE:       return "Pose";
	case LF_PHOTO_ROW_FRAME:      return "Frame";
	case LF_PHOTO_ROW_GRID:       return "Grid";
	case LF_PHOTO_ROW_HUD:        return "Game HUD";
	case LF_PHOTO_ROW_SCALE:      return "Resolution";
	case LF_PHOTO_ROW_TIMER:      return "Self timer";
	case LF_PHOTO_ROW_RESET:      return "Reset look and lens";
	case LF_PHOTO_ROW_SHOOT:      return "Take the photo";
	case LF_PHOTO_ROW_EXIT:       return "Leave photo mode";
	default:                      return "";
	}
}

gboolean
lf_photo_row_is_button(LfPhotoRow row)
{
	return row == LF_PHOTO_ROW_RESET || row == LF_PHOTO_ROW_SHOOT || row == LF_PHOTO_ROW_EXIT;
}

/* the index of the choice nearest @value (cycling helpers) */
static guint
nearest_float(
	const gfloat *choices,
	guint         n,
	gfloat        value
){
	guint best;
	guint i;

	best = 0;
	for (i = 1; i < n; i++)
		if (fabsf(choices[i] - value) < fabsf(choices[best] - value))
			best = i;
	return best;
}

static guint
wrap_index(
	guint n,
	guint index,
	gint  direction
){
	return (guint)(((gint)index + (direction < 0 ? -1 : 1) + (gint)n) % (gint)n);
}

gchar *
lf_photo_row_get_value(
	LfPhoto    *self,
	LfPhotoRow  row
){
	LrgPhotoCameraController *camera;
	LrgPhotoLook *look;
	LrgPhotoDof *dof;
	gfloat hour;
	gint w;
	gint h;
	const gchar *text;

	g_return_val_if_fail(LF_IS_PHOTO(self), NULL);

	camera = lrg_photo_mode_get_camera_controller(self->mode);
	look = lrg_photo_mode_get_look(self->mode);
	dof = lrg_photo_mode_get_dof(self->mode);
	switch (row) {
	case LF_PHOTO_ROW_CAMERA:
		return g_strdup(camera != NULL && lrg_photo_camera_controller_get_mode(camera) ==
		                LRG_PHOTO_CAMERA_MODE_ORBIT ? "Orbit the player" : "Free");
	case LF_PHOTO_ROW_FOV:
		return g_strdup_printf("%.0f deg", camera != NULL ? lrg_photo_camera_controller_get_fov(camera) : 60.0f);
	case LF_PHOTO_ROW_ROLL:
		return g_strdup_printf("%+.0f deg", camera != NULL ? lrg_photo_camera_controller_get_roll(camera) : 0.0f);
	case LF_PHOTO_ROW_DOF:
		return g_strdup(lrg_photo_dof_get_enabled(dof) ? "On" : "Off");
	case LF_PHOTO_ROW_FOCUS:
		return g_strdup_printf("%.1f m", lrg_photo_dof_get_focus_distance(dof));
	case LF_PHOTO_ROW_APERTURE:
		return g_strdup_printf("f/%.1f", lrg_photo_dof_get_aperture(dof));
	case LF_PHOTO_ROW_PRESET:
		return g_strdup(lrg_photo_preset_get_label(lrg_photo_look_get_preset(look)));
	case LF_PHOTO_ROW_EXPOSURE:
		return g_strdup_printf("%+.2f EV", lrg_photo_look_get_exposure(look));
	case LF_PHOTO_ROW_CONTRAST:
		return g_strdup_printf("%.2f", lrg_photo_look_get_contrast(look));
	case LF_PHOTO_ROW_SATURATION:
		return g_strdup_printf("%.2f", lrg_photo_look_get_saturation(look));
	case LF_PHOTO_ROW_VIGNETTE:
		return g_strdup_printf("%.0f%%", lrg_photo_look_get_vignette(look) * 100.0f);
	case LF_PHOTO_ROW_GRAIN:
		return g_strdup_printf("%.0f%%", lrg_photo_look_get_grain(look) * 100.0f);
	case LF_PHOTO_ROW_LUT:
		return g_strdup(lf_photo_get_lut_label(self->lut_index));
	case LF_PHOTO_ROW_TIME:
		if (!lrg_photo_mode_get_time_of_day(self->mode, &hour))
			return g_strdup("");
		return g_strdup_printf("%02d:%02d%s", (gint)hour, (gint)((hour - floorf(hour)) * 60.0f),
		                       lrg_photo_mode_has_time_override(self->mode) ? " *" : "");
	case LF_PHOTO_ROW_WEATHER:
		text = lrg_photo_mode_get_weather(self->mode);
		return g_strdup_printf("%s%s", text != NULL ? text : "?",
		                       lrg_photo_mode_get_weather_override(self->mode) != NULL ? " *" : "");
	case LF_PHOTO_ROW_POSE:
		return g_strdup(lf_body_pose_get_label(self->pose));
	case LF_PHOTO_ROW_FRAME:
		return g_strdup(lrg_photo_frame_get_label(lrg_photo_mode_get_frame(self->mode)));
	case LF_PHOTO_ROW_GRID:
		return g_strdup(lrg_photo_grid_get_label(lrg_photo_mode_get_grid(self->mode)));
	case LF_PHOTO_ROW_HUD:
		return g_strdup(lrg_photo_mode_get_hud_visible(self->mode) ? "Shown" : "Hidden");
	case LF_PHOTO_ROW_SCALE: {
		guint scale;

		/* the size of the photo of a 1920 x 1080 window is the example the
		 * window glue replaces with the real window's */
		scale = lrg_photo_mode_get_capture_scale(self->mode);
		w = 0;
		h = 0;
		(void)lrg_photo_mode_get_capture_size(self->mode, 1920, 1080, &w, &h);
		return g_strdup_printf("x%u", scale);
	}
	case LF_PHOTO_ROW_TIMER:
		if (lrg_photo_mode_get_timer_seconds(self->mode) <= 0.0f)
			return g_strdup("Off");
		return g_strdup_printf("%.0f s", lrg_photo_mode_get_timer_seconds(self->mode));
	default:
		return g_strdup("");
	}
}

gboolean
lf_photo_row_step(
	LfPhoto    *self,
	LfPhotoRow  row,
	gint        direction,
	gboolean    fast
){
	LrgPhotoCameraController *camera;
	LrgPhotoLook *look;
	LrgPhotoDof *dof;
	gfloat factor;
	gfloat value;
	gfloat hour;
	guint index;

	g_return_val_if_fail(LF_IS_PHOTO(self), FALSE);

	direction = direction < 0 ? -1 : 1;
	factor = fast ? STEP_FAST : 1.0f;
	camera = lrg_photo_mode_get_camera_controller(self->mode);
	look = lrg_photo_mode_get_look(self->mode);
	dof = lrg_photo_mode_get_dof(self->mode);
	switch (row) {
	case LF_PHOTO_ROW_CAMERA:
		if (camera == NULL)
			return FALSE;
		if (lrg_photo_camera_controller_get_mode(camera) == LRG_PHOTO_CAMERA_MODE_ORBIT) {
			lrg_photo_camera_controller_set_mode(camera, LRG_PHOTO_CAMERA_MODE_FREE);
		} else {
			gfloat anchor[3];

			/* orbit the player: the camera stays, the player is the subject */
			if (!host_get_anchor(LRG_PHOTO_HOST(self), anchor))
				anchor[0] = anchor[1] = anchor[2] = 0.0f;
			lrg_photo_camera_controller_focus_on(camera, anchor[0], anchor[1], anchor[2]);
		}
		return TRUE;
	case LF_PHOTO_ROW_FOV:
		if (camera == NULL)
			return FALSE;
		value = CLAMP(lrg_photo_camera_controller_get_fov(camera) + (gfloat)direction * STEP_FOV * (fast ? 3.0f : 1.0f),
		              FOV_MIN, FOV_MAX);
		lrg_photo_camera_controller_set_fov(camera, value);
		return TRUE;
	case LF_PHOTO_ROW_ROLL:
		if (camera == NULL)
			return FALSE;
		value = CLAMP(lrg_photo_camera_controller_get_roll(camera) + (gfloat)direction * STEP_ROLL * (fast ? 3.0f : 1.0f),
		              -ROLL_LIMIT, ROLL_LIMIT);
		lrg_photo_camera_controller_set_roll(camera, value);
		return TRUE;
	case LF_PHOTO_ROW_DOF:
		lrg_photo_dof_set_enabled(dof, !lrg_photo_dof_get_enabled(dof));
		return TRUE;
	case LF_PHOTO_ROW_FOCUS:
		value = lrg_photo_dof_get_focus_distance(dof);
		value *= direction > 0 ? (fast ? 1.5f : 1.1f) : 1.0f / (fast ? 1.5f : 1.1f);
		lrg_photo_dof_set_focus_distance(dof, value);
		return TRUE;
	case LF_PHOTO_ROW_APERTURE:
		index = nearest_float(f_stops, G_N_ELEMENTS(f_stops), lrg_photo_dof_get_aperture(dof));
		index = (guint)CLAMP((gint)index + direction, 0, (gint)G_N_ELEMENTS(f_stops) - 1);
		lrg_photo_dof_set_aperture(dof, f_stops[index]);
		return TRUE;
	case LF_PHOTO_ROW_PRESET:
		index = wrap_index(LRG_PHOTO_PRESET_COUNT, (guint)lrg_photo_look_get_preset(look), direction);
		lrg_photo_look_apply_preset(look, (LrgPhotoPreset)index);
		return TRUE;
	case LF_PHOTO_ROW_EXPOSURE:
		lrg_photo_look_set_exposure(look, lrg_photo_look_get_exposure(look) + (gfloat)direction * STEP_EV * factor);
		return TRUE;
	case LF_PHOTO_ROW_CONTRAST:
		lrg_photo_look_set_contrast(look, lrg_photo_look_get_contrast(look) + (gfloat)direction * STEP_UNIT * factor);
		return TRUE;
	case LF_PHOTO_ROW_SATURATION:
		lrg_photo_look_set_saturation(look, lrg_photo_look_get_saturation(look) + (gfloat)direction * STEP_UNIT * factor);
		return TRUE;
	case LF_PHOTO_ROW_VIGNETTE:
		lrg_photo_look_set_vignette(look, lrg_photo_look_get_vignette(look) + (gfloat)direction * STEP_UNIT * factor);
		return TRUE;
	case LF_PHOTO_ROW_GRAIN:
		lrg_photo_look_set_grain(look, lrg_photo_look_get_grain(look) + (gfloat)direction * STEP_UNIT * factor);
		return TRUE;
	case LF_PHOTO_ROW_LUT:
		lf_photo_set_lut_index(self, wrap_index(lf_photo_get_lut_count(), self->lut_index, direction));
		return TRUE;
	case LF_PHOTO_ROW_TIME:
		if (!lrg_photo_mode_get_time_of_day(self->mode, &hour))
			return FALSE;
		return lrg_photo_mode_set_time_of_day(self->mode, hour + (gfloat)direction * STEP_HOURS * (fast ? 6.0f : 1.0f));
	case LF_PHOTO_ROW_WEATHER: {
		const gchar *current;
		guint n;
		guint i;

		current = lrg_photo_mode_get_weather(self->mode);
		for (n = 0; weather_ids[n] != NULL; n++)
			;
		index = 0;
		for (i = 0; i < n; i++)
			if (g_strcmp0(weather_ids[i], current) == 0)
				index = i;
		return lrg_photo_mode_set_weather(self->mode, weather_ids[wrap_index(n, index, direction)]);
	}
	case LF_PHOTO_ROW_POSE:
		lf_photo_set_pose(self, (LfBodyPose)wrap_index(LF_BODY_POSE_COUNT, (guint)self->pose, direction));
		return TRUE;
	case LF_PHOTO_ROW_FRAME:
		index = wrap_index(5, (guint)lrg_photo_mode_get_frame(self->mode), direction);
		lrg_photo_mode_set_frame(self->mode, (LrgPhotoFrame)index);
		return TRUE;
	case LF_PHOTO_ROW_GRID:
		index = wrap_index(5, (guint)lrg_photo_mode_get_grid(self->mode), direction);
		lrg_photo_mode_set_grid(self->mode, (LrgPhotoGrid)index);
		return TRUE;
	case LF_PHOTO_ROW_HUD:
		lrg_photo_mode_set_hud_visible(self->mode, !lrg_photo_mode_get_hud_visible(self->mode));
		return TRUE;
	case LF_PHOTO_ROW_SCALE:
		index = 0;
		{
			guint i;

			for (i = 0; i < G_N_ELEMENTS(scale_choices); i++)
				if (scale_choices[i] <= lrg_photo_mode_get_capture_scale(self->mode))
					index = i;
		}
		lrg_photo_mode_set_capture_scale(self->mode,
		                                 scale_choices[wrap_index(G_N_ELEMENTS(scale_choices), index, direction)]);
		return TRUE;
	case LF_PHOTO_ROW_TIMER:
		index = nearest_float(timer_choices, G_N_ELEMENTS(timer_choices),
		                      lrg_photo_mode_get_timer_seconds(self->mode));
		lrg_photo_mode_set_timer_seconds(self->mode,
		                                 timer_choices[wrap_index(G_N_ELEMENTS(timer_choices), index, direction)]);
		return TRUE;
	default:
		return FALSE;
	}
}

gboolean
lf_photo_row_activate(
	LfPhoto    *self,
	LfPhotoRow  row
){
	g_autoptr(GError) error = NULL;
	LrgPhotoCameraController *camera;
	LrgPhotoDof *dof;

	g_return_val_if_fail(LF_IS_PHOTO(self), FALSE);

	dof = lrg_photo_mode_get_dof(self->mode);
	camera = lrg_photo_mode_get_camera_controller(self->mode);
	switch (row) {
	case LF_PHOTO_ROW_RESET:
		lrg_photo_look_reset(lrg_photo_mode_get_look(self->mode));
		lf_photo_set_lut_index(self, 0);
		lrg_photo_dof_set_enabled(dof, FALSE);
		lrg_photo_dof_set_aperture(dof, 4.0f);
		lrg_photo_dof_set_focus_distance(dof, 10.0f);
		if (camera != NULL) {
			lrg_photo_camera_controller_set_roll(camera, 0.0f);
			lrg_photo_camera_controller_set_fov(camera, 60.0f);
		}
		lrg_photo_mode_set_frame(self->mode, LRG_PHOTO_FRAME_NONE);
		return TRUE;
	case LF_PHOTO_ROW_SHOOT:
		if (!lrg_photo_mode_shoot(self->mode, &error)) {
			set_message(self, error->message);
			return FALSE;
		}
		return TRUE;
	case LF_PHOTO_ROW_EXIT:
		lf_photo_exit(self);
		return TRUE;
	case LF_PHOTO_ROW_FOCUS:
		/* focus on the player: the distance from the camera to the anchor */
		if (camera != NULL) {
			lrg_photo_dof_set_focus_distance(dof, lrg_photo_camera_controller_get_distance_to_anchor(camera));
			return TRUE;
		}
		return FALSE;
	default:
		return lf_photo_row_step(self, row, 1, FALSE);
	}
}
