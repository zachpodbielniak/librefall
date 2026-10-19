/*
 * lf-mw-animation.c - keyframe animation from Morrowind KF and NIF files
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Track collection follows the KF layout described in the header;
 * sampling implements the standard interpolation formulas (linear,
 * cubic Hermite, Kochanek-Bartels, quaternion slerp) over the parsed
 * NifKeyframe of each track.  The animation keeps a reference to the
 * NIF so the keys are not copied.
 */

#include "librefall.h"
#include "mw/lf-mw-nif-private.h"

#include <math.h>
#include <string.h>

G_DEFINE_FLAGS_TYPE(LfMwChannels, lf_mw_channels,
	G_DEFINE_ENUM_VALUE(LF_MW_CHANNEL_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_MW_CHANNEL_TRANSLATION, "translation"),
	G_DEFINE_ENUM_VALUE(LF_MW_CHANNEL_ROTATION, "rotation"),
	G_DEFINE_ENUM_VALUE(LF_MW_CHANNEL_SCALE, "scale"))

typedef struct {
	gchar             *name;
	const NifKeyframe *keys;
} Track;

typedef struct {
	gfloat  time;
	gchar  *text;
} TextKey;

struct _LfMwAnimation {
	gint      ref_count;
	LfMwNif  *nif;
	gboolean  sequence;
	gfloat    start;
	gfloat    stop;
	GArray   *tracks;     /* Track */
	GArray   *text_keys;  /* TextKey */
};

G_DEFINE_BOXED_TYPE(LfMwAnimation, lf_mw_animation, lf_mw_animation_ref, lf_mw_animation_unref)

static void
track_clear(gpointer data)
{
	g_free(((Track *)data)->name);
}

static void
text_key_clear(gpointer data)
{
	g_free(((TextKey *)data)->text);
}

LfMwAnimation *
lf_mw_animation_ref(LfMwAnimation *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_mw_animation_unref(LfMwAnimation *self)
{
	g_return_if_fail(self != NULL);

	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_array_unref(self->tracks);
	g_array_unref(self->text_keys);
	g_object_unref(self->nif);
	g_free(self);
}

/* --- collection --- */

static void
note_times(
	LfMwAnimation  *self,
	const NifBlock *controller
){
	if (self->tracks->len == 0) {
		self->start = controller->start_time;
		self->stop = controller->stop_time;
		return;
	}
	self->start = MIN(self->start, controller->start_time);
	self->stop = MAX(self->stop, controller->stop_time);
}

static gboolean
add_track(
	LfMwAnimation  *self,
	const gchar    *name,
	gint32          controller,
	GError        **error
){
	const NifBlock *c;
	const NifBlock *data;
	Track track;

	c = lf_mw_nif_peek_block(self->nif, (guint)controller);
	if (c->data < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: keyframe controller %d has no data", lf_mw_nif_get_name(self->nif),
		            controller);
		return FALSE;
	}
	data = lf_mw_nif_peek_block(self->nif, (guint)c->data);
	if (data->keyframe == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: keyframe controller %d uses %s as its data",
		            lf_mw_nif_get_name(self->nif), controller, data->type_name);
		return FALSE;
	}
	note_times(self, c);
	track.name = g_strdup(name);
	track.keys = data->keyframe;
	g_array_append_val(self->tracks, track);
	return TRUE;
}

static void
add_text_keys(
	LfMwAnimation  *self,
	const NifBlock *b
){
	guint i;

	for (i = 0; b->text_keys != NULL && i < b->text_keys->len; i++) {
		const NifTextKey *src = &g_array_index(b->text_keys, NifTextKey, i);
		TextKey key;

		key.time = src->time;
		key.text = g_strdup(src->text);
		g_array_append_val(self->text_keys, key);
	}
}

/* the KF layout: bone names on the extra chain, controllers on theirs */
static gboolean
collect_sequence(
	LfMwAnimation  *self,
	const NifBlock *root,
	GError        **error
){
	g_autoptr(GPtrArray) names = NULL;
	gint32 extra;
	gint32 controller;
	guint index;
	guint guard;

	names = g_ptr_array_new();
	guard = 0;
	for (extra = root->extra_data; extra >= 0 && guard < lf_mw_nif_get_block_count(self->nif);
	     guard++) {
		const NifBlock *e = lf_mw_nif_peek_block(self->nif, (guint)extra);

		if (e->kind == NIF_KIND_TEXT_KEYS)
			add_text_keys(self, e);
		else if (e->kind == NIF_KIND_STRING_EXTRA)
			g_ptr_array_add(names, e->string_value);
		extra = e->next_extra;
	}

	index = 0;
	guard = 0;
	for (controller = root->controller;
	     controller >= 0 && guard < lf_mw_nif_get_block_count(self->nif); guard++) {
		const NifBlock *c = lf_mw_nif_peek_block(self->nif, (guint)controller);

		if (g_strcmp0(c->type_name, "NiKeyframeController") == 0) {
			if (index >= names->len) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "%s: %u bone names for more keyframe controllers",
				            lf_mw_nif_get_name(self->nif), names->len);
				return FALSE;
			}
			if (!add_track(self, (const gchar *)g_ptr_array_index(names, index),
			               controller, error))
				return FALSE;
			index++;
		}
		controller = c->next_controller;
	}
	if (index != names->len) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: %u bone names but %u keyframe controllers",
		            lf_mw_nif_get_name(self->nif), names->len, index);
		return FALSE;
	}
	return TRUE;
}

/* an ordinary NIF: every node's keyframe controllers, named by the node */
static gboolean
collect_nodes(
	LfMwAnimation  *self,
	GError        **error
){
	guint n;
	guint i;

	n = lf_mw_nif_get_block_count(self->nif);
	for (i = 0; i < n; i++) {
		const NifBlock *b = lf_mw_nif_peek_block(self->nif, i);
		gint32 controller;
		guint guard;

		if (b->kind == NIF_KIND_TEXT_KEYS)
			add_text_keys(self, b);
		if (b->kind != NIF_KIND_NODE && b->kind != NIF_KIND_TRI_SHAPE)
			continue;
		guard = 0;
		for (controller = b->controller; controller >= 0 && guard < n; guard++) {
			const NifBlock *c = lf_mw_nif_peek_block(self->nif, (guint)controller);

			if (g_strcmp0(c->type_name, "NiKeyframeController") == 0 &&
			    !add_track(self, b->name, controller, error))
				return FALSE;
			controller = c->next_controller;
		}
	}
	return TRUE;
}

LfMwAnimation *
lf_mw_animation_new_from_nif(
	LfMwNif  *nif,
	GError  **error
){
	g_autoptr(LfMwAnimation) self = NULL;
	gint root;

	g_return_val_if_fail(LF_IS_MW_NIF(nif), NULL);

	self = g_new0(LfMwAnimation, 1);
	self->ref_count = 1;
	self->nif = g_object_ref(nif);
	self->tracks = g_array_new(FALSE, TRUE, sizeof(Track));
	g_array_set_clear_func(self->tracks, track_clear);
	self->text_keys = g_array_new(FALSE, TRUE, sizeof(TextKey));
	g_array_set_clear_func(self->text_keys, text_key_clear);

	root = lf_mw_nif_get_root(nif, 0);
	if (root >= 0 &&
	    lf_mw_nif_peek_block(nif, (guint)root)->kind == NIF_KIND_SEQUENCE_HELPER) {
		self->sequence = TRUE;
		if (!collect_sequence(self, lf_mw_nif_peek_block(nif, (guint)root), error))
			return NULL;
	} else if (!collect_nodes(self, error)) {
		return NULL;
	}
	return g_steal_pointer(&self);
}

/* --- queries --- */

gboolean
lf_mw_animation_is_sequence(LfMwAnimation *self)
{
	g_return_val_if_fail(self != NULL, FALSE);
	return self->sequence;
}

gfloat
lf_mw_animation_get_start_time(LfMwAnimation *self)
{
	g_return_val_if_fail(self != NULL, 0.0f);
	return self->start;
}

gfloat
lf_mw_animation_get_stop_time(LfMwAnimation *self)
{
	g_return_val_if_fail(self != NULL, 0.0f);
	return self->stop;
}

guint
lf_mw_animation_get_text_key_count(LfMwAnimation *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->text_keys->len;
}

const gchar *
lf_mw_animation_get_text_key(
	LfMwAnimation *self,
	guint          index,
	gfloat        *out_time
){
	const TextKey *key;

	g_return_val_if_fail(self != NULL, NULL);

	if (index >= self->text_keys->len)
		return NULL;
	key = &g_array_index(self->text_keys, TextKey, index);
	if (out_time != NULL)
		*out_time = key->time;
	return key->text;
}

/*
 * parse_marker:
 * Splits one marker line "Group: Event" into a lower-case group and
 * event with surrounding blanks removed; FALSE when there is no colon.
 */
static gboolean
parse_marker(
	const gchar  *line,
	gchar       **out_group,
	gchar       **out_event
){
	const gchar *colon;
	g_autofree gchar *group = NULL;
	g_autofree gchar *event = NULL;

	colon = strchr(line, ':');
	if (colon == NULL)
		return FALSE;
	group = g_strndup(line, (gsize)(colon - line));
	event = g_strdup(colon + 1);
	g_strstrip(group);
	g_strstrip(event);
	*out_group = g_ascii_strdown(group, -1);
	*out_event = g_ascii_strdown(event, -1);
	return TRUE;
}

GStrv
lf_mw_animation_get_group_names(LfMwAnimation *self)
{
	g_autoptr(GStrvBuilder) builder = NULL;
	g_autoptr(GHashTable) seen = NULL;
	guint i;

	g_return_val_if_fail(self != NULL, NULL);

	builder = g_strv_builder_new();
	seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	for (i = 0; i < self->text_keys->len; i++) {
		g_auto(GStrv) lines = NULL;
		guint l;

		lines = g_strsplit_set(g_array_index(self->text_keys, TextKey, i).text, "\r\n", -1);
		for (l = 0; lines[l] != NULL; l++) {
			g_autofree gchar *group = NULL;
			g_autofree gchar *event = NULL;

			if (!parse_marker(lines[l], &group, &event))
				continue;
			if (strcmp(event, "start") != 0 || g_hash_table_contains(seen, group))
				continue;
			g_strv_builder_add(builder, group);
			g_hash_table_add(seen, g_steal_pointer(&group));
		}
	}
	return g_strv_builder_end(builder);
}

gboolean
lf_mw_animation_find_group(
	LfMwAnimation *self,
	const gchar   *group,
	gfloat        *out_start,
	gfloat        *out_stop
){
	g_autofree gchar *wanted = NULL;
	gboolean have_start;
	gboolean have_stop;
	guint i;

	g_return_val_if_fail(self != NULL, FALSE);
	g_return_val_if_fail(group != NULL, FALSE);

	wanted = g_ascii_strdown(group, -1);
	have_start = FALSE;
	have_stop = FALSE;
	for (i = 0; i < self->text_keys->len; i++) {
		const TextKey *key = &g_array_index(self->text_keys, TextKey, i);
		g_auto(GStrv) lines = NULL;
		guint l;

		lines = g_strsplit_set(key->text, "\r\n", -1);
		for (l = 0; lines[l] != NULL; l++) {
			g_autofree gchar *name = NULL;
			g_autofree gchar *event = NULL;

			if (!parse_marker(lines[l], &name, &event) || strcmp(name, wanted) != 0)
				continue;
			if (!have_start && strcmp(event, "start") == 0) {
				have_start = TRUE;
				if (out_start != NULL)
					*out_start = key->time;
			} else if (have_start && !have_stop && strcmp(event, "stop") == 0) {
				have_stop = TRUE;
				if (out_stop != NULL)
					*out_stop = key->time;
			}
		}
	}
	return have_start && have_stop;
}

/*
 * marker_search:
 * Finds the first marker line of @group with @event in a key at or
 * after @not_before; continuation lines (no colon) inherit the group of
 * the key's previous line.
 */
static gboolean
marker_search(
	LfMwAnimation *self,
	const gchar   *group,
	const gchar   *event,
	gfloat         not_before,
	gfloat        *out_time
){
	g_autofree gchar *wanted_group = NULL;
	g_autofree gchar *wanted_event = NULL;
	guint i;

	wanted_group = g_ascii_strdown(group, -1);
	wanted_event = g_ascii_strdown(event, -1);
	for (i = 0; i < self->text_keys->len; i++) {
		const TextKey *key = &g_array_index(self->text_keys, TextKey, i);
		g_auto(GStrv) lines = NULL;
		g_autofree gchar *current = NULL;
		guint l;

		if (key->time < not_before)
			continue;
		lines = g_strsplit_set(key->text, "\r\n", -1);
		for (l = 0; lines[l] != NULL; l++) {
			g_autofree gchar *name = NULL;
			g_autofree gchar *ev = NULL;

			if (parse_marker(lines[l], &name, &ev)) {
				g_free(current);
				current = g_strdup(name);
			} else {
				if (current == NULL)
					continue;
				ev = g_ascii_strdown(lines[l], -1);
				g_strstrip(ev);
				name = g_strdup(current);
			}
			if (strcmp(name, wanted_group) == 0 && strcmp(ev, wanted_event) == 0) {
				if (out_time != NULL)
					*out_time = key->time;
				return TRUE;
			}
		}
	}
	return FALSE;
}

gboolean
lf_mw_animation_find_marker(
	LfMwAnimation *self,
	const gchar   *group,
	const gchar   *event,
	gfloat        *out_time
){
	g_return_val_if_fail(self != NULL, FALSE);
	g_return_val_if_fail(group != NULL && event != NULL, FALSE);

	return marker_search(self, group, event, -G_MAXFLOAT, out_time);
}

gboolean
lf_mw_animation_find_marker_range(
	LfMwAnimation *self,
	const gchar   *group,
	const gchar   *start_event,
	const gchar   *stop_event,
	gfloat        *out_start,
	gfloat        *out_stop
){
	gfloat start;
	gfloat stop;

	g_return_val_if_fail(self != NULL, FALSE);
	g_return_val_if_fail(group != NULL && start_event != NULL && stop_event != NULL, FALSE);

	if (!marker_search(self, group, start_event, -G_MAXFLOAT, &start))
		return FALSE;
	if (!marker_search(self, group, stop_event, start, &stop))
		return FALSE;
	if (out_start != NULL)
		*out_start = start;
	if (out_stop != NULL)
		*out_stop = stop;
	return TRUE;
}

guint
lf_mw_animation_get_track_count(LfMwAnimation *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->tracks->len;
}

const gchar *
lf_mw_animation_get_track_name(
	LfMwAnimation *self,
	guint          track
){
	g_return_val_if_fail(self != NULL, NULL);

	if (track >= self->tracks->len)
		return NULL;
	return g_array_index(self->tracks, Track, track).name;
}

gint
lf_mw_animation_find_track(
	LfMwAnimation *self,
	const gchar   *name
){
	guint i;

	g_return_val_if_fail(self != NULL, -1);
	g_return_val_if_fail(name != NULL, -1);

	for (i = 0; i < self->tracks->len; i++) {
		const gchar *n = g_array_index(self->tracks, Track, i).name;

		if (n != NULL && g_ascii_strcasecmp(n, name) == 0)
			return (gint)i;
	}
	return -1;
}

static guint
group_len(const NifKeyGroup *g)
{
	return g->keys != NULL ? g->keys->len : 0;
}

LfMwChannels
lf_mw_animation_get_track_keys(
	LfMwAnimation *self,
	guint          track,
	guint         *out_rotations,
	guint         *out_translations,
	guint         *out_scales
){
	const NifKeyframe *k;
	guint rot;
	LfMwChannels channels;

	g_return_val_if_fail(self != NULL, LF_MW_CHANNEL_NONE);

	if (track >= self->tracks->len)
		return LF_MW_CHANNEL_NONE;
	k = g_array_index(self->tracks, Track, track).keys;
	if (k->rotation_type == LF_MW_KEY_TYPE_XYZ_ROTATION)
		rot = MAX(group_len(&k->xyz[0]), MAX(group_len(&k->xyz[1]), group_len(&k->xyz[2])));
	else
		rot = k->rotations != NULL ? k->rotations->len : 0;

	if (out_rotations != NULL)
		*out_rotations = rot;
	if (out_translations != NULL)
		*out_translations = group_len(&k->translations);
	if (out_scales != NULL)
		*out_scales = group_len(&k->scales);

	channels = LF_MW_CHANNEL_NONE;
	if (rot > 0)
		channels |= LF_MW_CHANNEL_ROTATION;
	if (group_len(&k->translations) > 0)
		channels |= LF_MW_CHANNEL_TRANSLATION;
	if (group_len(&k->scales) > 0)
		channels |= LF_MW_CHANNEL_SCALE;
	return channels;
}

LfMwKeyType
lf_mw_animation_get_track_rotation_type(
	LfMwAnimation *self,
	guint          track
){
	g_return_val_if_fail(self != NULL, LF_MW_KEY_TYPE_NONE);

	if (track >= self->tracks->len)
		return LF_MW_KEY_TYPE_NONE;
	return (LfMwKeyType)g_array_index(self->tracks, Track, track).keys->rotation_type;
}

/* --- sampling --- */

/* the last key at or before @time (0 when @time is before every key) */
static guint
find_segment(
	GArray *keys,
	gfloat  time
){
	guint lo;
	guint hi;

	lo = 0;
	hi = keys->len;
	while (hi - lo > 1) {
		guint mid = (lo + hi) / 2;

		if (g_array_index(keys, NifKey, mid).time <= time)
			lo = mid;
		else
			hi = mid;
	}
	return lo;
}

/*
 * tbc_tangents:
 * Kochanek-Bartels outgoing (@out_source) and incoming (@out_dest)
 * tangents at key @i, per component; one-sided at the ends.
 */
static void
tbc_tangents(
	GArray *keys,
	guint   i,
	guint   ncomp,
	gfloat *out_source,
	gfloat *out_dest
){
	const NifKey *k = &g_array_index(keys, NifKey, i);
	const NifKey *prev = i > 0 ? &g_array_index(keys, NifKey, i - 1) : k;
	const NifKey *next = i + 1 < keys->len ? &g_array_index(keys, NifKey, i + 1) : k;
	gfloat t = k->tbc[0];
	gfloat b = k->tbc[1];
	gfloat c = k->tbc[2];
	guint n;

	for (n = 0; n < ncomp; n++) {
		gfloat in = k->value[n] - prev->value[n];
		gfloat out = next->value[n] - k->value[n];

		if (i == 0)
			in = out;
		if (i + 1 >= keys->len)
			out = in;
		out_source[n] = 0.5f * ((1 - t) * (1 + c) * (1 + b) * in + (1 - t) * (1 - c) * (1 - b) * out);
		out_dest[n] = 0.5f * ((1 - t) * (1 - c) * (1 + b) * in + (1 - t) * (1 + c) * (1 - b) * out);
	}
}

/* evaluates a scalar or vector key group at @time into @out */
gboolean
lf_mw_key_group_sample(
	const NifKeyGroup *group,
	guint              ncomp,
	gfloat             time,
	gfloat            *out
){
	GArray *keys;
	const NifKey *k0;
	const NifKey *k1;
	guint i;
	guint n;
	gfloat span;
	gfloat u;

	keys = group->keys;
	if (keys == NULL || keys->len == 0)
		return FALSE;

	i = find_segment(keys, time);
	k0 = &g_array_index(keys, NifKey, i);
	if (i + 1 >= keys->len || time <= k0->time || group->interpolation == LF_MW_KEY_TYPE_CONSTANT) {
		memcpy(out, k0->value, sizeof(gfloat) * ncomp);
		return TRUE;
	}
	k1 = &g_array_index(keys, NifKey, i + 1);
	span = k1->time - k0->time;
	u = span > 0.0f ? (time - k0->time) / span : 0.0f;
	u = CLAMP(u, 0.0f, 1.0f);

	if (group->interpolation == LF_MW_KEY_TYPE_LINEAR) {
		for (n = 0; n < ncomp; n++)
			out[n] = k0->value[n] + (k1->value[n] - k0->value[n]) * u;
		return TRUE;
	}

	/* cubic Hermite: quadratic keys store their tangents, TBC keys
	 * derive them from the neighbours */
	{
		gfloat u2 = u * u;
		gfloat u3 = u2 * u;
		gfloat h00 = 2 * u3 - 3 * u2 + 1;
		gfloat h10 = u3 - 2 * u2 + u;
		gfloat h01 = -2 * u3 + 3 * u2;
		gfloat h11 = u3 - u2;
		gfloat m0[4];
		gfloat m1[4];
		gfloat unused[4];

		if (group->interpolation == LF_MW_KEY_TYPE_TBC) {
			tbc_tangents(keys, i, ncomp, m0, unused);
			tbc_tangents(keys, i + 1, ncomp, unused, m1);
		} else {
			memcpy(m0, k0->forward, sizeof m0);
			memcpy(m1, k1->backward, sizeof m1);
		}
		for (n = 0; n < ncomp; n++)
			out[n] = h00 * k0->value[n] + h10 * m0[n] + h01 * k1->value[n] + h11 * m1[n];
	}
	return TRUE;
}

static void
quat_normalize(gfloat *q)
{
	gfloat len = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
	guint i;

	if (len < 1e-12f) {
		q[0] = 1.0f;
		q[1] = q[2] = q[3] = 0.0f;
		return;
	}
	for (i = 0; i < 4; i++)
		q[i] /= len;
}

/* spherical linear interpolation along the shorter arc (w x y z) */
static void
quat_slerp(
	const gfloat *a,
	const gfloat *b,
	gfloat        u,
	gfloat       *out
){
	gfloat dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
	gfloat sign = 1.0f;
	gfloat wa;
	gfloat wb;
	guint i;

	if (dot < 0.0f) {
		dot = -dot;
		sign = -1.0f;
	}
	if (dot > 0.9995f) {
		wa = 1.0f - u;
		wb = u;
	} else {
		gfloat theta = acosf(dot);
		gfloat s = sinf(theta);

		wa = sinf((1.0f - u) * theta) / s;
		wb = sinf(u * theta) / s;
	}
	for (i = 0; i < 4; i++)
		out[i] = wa * a[i] + wb * sign * b[i];
	quat_normalize(out);
}

/* Rz * Ry * Rx as a quaternion (w x y z) */
static void
quat_from_euler(
	gfloat  x,
	gfloat  y,
	gfloat  z,
	gfloat *out
){
	gfloat cx = cosf(x * 0.5f), sx = sinf(x * 0.5f);
	gfloat cy = cosf(y * 0.5f), sy = sinf(y * 0.5f);
	gfloat cz = cosf(z * 0.5f), sz = sinf(z * 0.5f);

	out[0] = cz * cy * cx + sz * sy * sx;
	out[1] = cz * cy * sx - sz * sy * cx;
	out[2] = cz * sy * cx + sz * cy * sx;
	out[3] = sz * cy * cx - cz * sy * sx;
}

static gboolean
sample_rotation(
	const NifKeyframe *k,
	gfloat             time,
	gfloat            *out
){
	GArray *keys;
	const NifKey *k0;
	const NifKey *k1;
	guint i;
	gfloat span;
	gfloat u;

	if (k->rotation_type == LF_MW_KEY_TYPE_XYZ_ROTATION) {
		gfloat angle[3] = { 0.0f, 0.0f, 0.0f };
		gboolean any = FALSE;
		guint axis;

		for (axis = 0; axis < 3; axis++)
			any = lf_mw_key_group_sample(&k->xyz[axis], 1, time, &angle[axis]) || any;
		if (!any)
			return FALSE;
		quat_from_euler(angle[0], angle[1], angle[2], out);
		return TRUE;
	}

	keys = k->rotations;
	if (keys == NULL || keys->len == 0)
		return FALSE;
	i = find_segment(keys, time);
	k0 = &g_array_index(keys, NifKey, i);
	if (i + 1 >= keys->len || time <= k0->time || k->rotation_type == LF_MW_KEY_TYPE_CONSTANT) {
		memcpy(out, k0->value, sizeof(gfloat) * 4);
		quat_normalize(out);
		return TRUE;
	}
	k1 = &g_array_index(keys, NifKey, i + 1);
	span = k1->time - k0->time;
	u = span > 0.0f ? CLAMP((time - k0->time) / span, 0.0f, 1.0f) : 0.0f;
	quat_slerp(k0->value, k1->value, u, out);
	return TRUE;
}

LfMwChannels
lf_mw_animation_sample(
	LfMwAnimation *self,
	guint          track,
	gfloat         time,
	gfloat        *out_translation,
	gfloat        *out_rotation,
	gfloat        *out_scale
){
	const NifKeyframe *k;
	LfMwChannels written;
	gfloat t[4];
	gfloat q[4];
	gfloat s[4];

	g_return_val_if_fail(self != NULL, LF_MW_CHANNEL_NONE);

	if (track >= self->tracks->len)
		return LF_MW_CHANNEL_NONE;
	k = g_array_index(self->tracks, Track, track).keys;

	written = LF_MW_CHANNEL_NONE;
	if (lf_mw_key_group_sample(&k->translations, 3, time, t)) {
		written |= LF_MW_CHANNEL_TRANSLATION;
		if (out_translation != NULL)
			memcpy(out_translation, t, sizeof(gfloat) * 3);
	}
	if (sample_rotation(k, time, q)) {
		written |= LF_MW_CHANNEL_ROTATION;
		if (out_rotation != NULL)
			memcpy(out_rotation, q, sizeof(gfloat) * 4);
	}
	if (lf_mw_key_group_sample(&k->scales, 1, time, s)) {
		written |= LF_MW_CHANNEL_SCALE;
		if (out_scale != NULL)
			*out_scale = s[0];
	}
	return written;
}
