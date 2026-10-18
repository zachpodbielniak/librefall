/*
 * lf-mw-animation.h - keyframe animation from Morrowind KF and NIF files
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MW_ANIMATION_H
#define LF_MW_ANIMATION_H

#include <glib-object.h>
#include "lf-types.h"
#include "mw/lf-mw-nif.h"

G_BEGIN_DECLS

/**
 * LfMwChannels:
 * @LF_MW_CHANNEL_NONE: the track has no keys
 * @LF_MW_CHANNEL_TRANSLATION: translation keys
 * @LF_MW_CHANNEL_ROTATION: rotation keys
 * @LF_MW_CHANNEL_SCALE: scale keys
 *
 * What a track animates (lf_mw_animation_sample() fills only these).
 */
typedef enum {
	LF_MW_CHANNEL_NONE = 0,
	LF_MW_CHANNEL_TRANSLATION = 1 << 0,
	LF_MW_CHANNEL_ROTATION = 1 << 1,
	LF_MW_CHANNEL_SCALE = 1 << 2
} LfMwChannels;

GType lf_mw_channels_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MW_CHANNELS (lf_mw_channels_get_type())

#define LF_TYPE_MW_ANIMATION (lf_mw_animation_get_type())

/**
 * LfMwAnimation:
 *
 * The keyframe tracks and text keys of a NIF.  A Morrowind x*.kf file
 * is a NiSequenceStreamHelper whose extra data chain holds a
 * NiTextKeyExtraData (the group markers, "Idle: Start", "Idle: Stop",
 * sound and hit markers) followed by one NiStringExtraData per bone,
 * and whose controller chain holds one NiKeyframeController per bone
 * in the same order.  In an ordinary NIF the tracks are the
 * NiKeyframeControllers attached to its nodes, named after the nodes.
 *
 * Sampling interpolates per key type: linear and constant keys, cubic
 * Hermite for quadratic keys (their stored tangents), Kochanek-Bartels
 * for TBC keys, spherical linear interpolation for quaternion
 * rotations of any type, and Euler XYZ rotations composed as
 * Rz * Ry * Rx.  Times before the first key hold the first value and
 * after the last key the last value.
 *
 * Reference-counted and immutable; it keeps the #LfMwNif alive.
 */
typedef struct _LfMwAnimation LfMwAnimation;

GType
lf_mw_animation_get_type(void) G_GNUC_CONST;

/**
 * lf_mw_animation_new_from_nif:
 * @nif: a parsed KF or NIF
 * @error: return location for a #GError
 *
 * A KF whose bone names and controllers do not pair up, or controllers
 * without keyframe data, are %LF_ERROR_INVALID_DATA.  A NIF without
 * any keyframe controller gives an animation with no tracks.
 *
 * Returns: (transfer full) (nullable): the animation, or %NULL
 */
LfMwAnimation *
lf_mw_animation_new_from_nif(
	LfMwNif  *nif,
	GError  **error
);

/**
 * lf_mw_animation_ref:
 * @self: an #LfMwAnimation
 *
 * Returns: (transfer full): @self
 */
LfMwAnimation *
lf_mw_animation_ref(LfMwAnimation *self);

/**
 * lf_mw_animation_unref:
 * @self: an #LfMwAnimation
 */
void
lf_mw_animation_unref(LfMwAnimation *self);

/**
 * lf_mw_animation_is_sequence:
 * @self: an #LfMwAnimation
 *
 * Returns: %TRUE when the file is a KF (NiSequenceStreamHelper root)
 */
gboolean
lf_mw_animation_is_sequence(LfMwAnimation *self);

/**
 * lf_mw_animation_get_start_time:
 * @self: an #LfMwAnimation
 *
 * Returns: the earliest controller start time, in seconds
 */
gfloat
lf_mw_animation_get_start_time(LfMwAnimation *self);

/**
 * lf_mw_animation_get_stop_time:
 * @self: an #LfMwAnimation
 *
 * Returns: the latest controller stop time, in seconds
 */
gfloat
lf_mw_animation_get_stop_time(LfMwAnimation *self);

/**
 * lf_mw_animation_get_text_key_count:
 * @self: an #LfMwAnimation
 *
 * Returns: the number of text keys
 */
guint
lf_mw_animation_get_text_key_count(LfMwAnimation *self);

/**
 * lf_mw_animation_get_text_key:
 * @self: an #LfMwAnimation
 * @index: a text key index
 * @out_time: (out) (optional): its time in seconds
 *
 * Returns: (transfer none) (nullable): its text (may span several
 *   lines, one marker each)
 */
const gchar *
lf_mw_animation_get_text_key(
	LfMwAnimation *self,
	guint          index,
	gfloat        *out_time
);

/**
 * lf_mw_animation_get_group_names:
 * @self: an #LfMwAnimation
 *
 * Returns: (transfer full): every animation group with a "Group: Start"
 *   marker, in order of appearance, lower case
 */
GStrv
lf_mw_animation_get_group_names(LfMwAnimation *self);

/**
 * lf_mw_animation_find_group:
 * @self: an #LfMwAnimation
 * @group: a group name such as "idle" or "walkforward", any case
 * @out_start: (out) (optional): the "Group: Start" time
 * @out_stop: (out) (optional): the "Group: Stop" time
 *
 * Returns: %TRUE when both markers exist
 */
gboolean
lf_mw_animation_find_group(
	LfMwAnimation *self,
	const gchar   *group,
	gfloat        *out_start,
	gfloat        *out_stop
);

/**
 * lf_mw_animation_find_marker:
 * @self: an #LfMwAnimation
 * @group: a group such as "weapononehand", any case
 * @event: an event such as "chop start" or "self release", any case
 * @out_time: (out) (optional): the marker's time
 *
 * Finds the first "Group: Event" marker.  A text key may hold several
 * lines; a line without a colon continues the group of the line before
 * it in the same key ("WeaponOneHand: Chop Hit" then "Chop Small Follow
 * Start").
 *
 * Returns: %TRUE when the marker exists
 */
gboolean
lf_mw_animation_find_marker(
	LfMwAnimation *self,
	const gchar   *group,
	const gchar   *event,
	gfloat        *out_time
);

/**
 * lf_mw_animation_find_marker_range:
 * @self: an #LfMwAnimation
 * @group: a group, any case
 * @start_event: the event opening the range, such as "chop start"
 * @stop_event: the event closing it, such as "chop small follow stop"
 * @out_start: (out) (optional): the start time
 * @out_stop: (out) (optional): the first @stop_event at or after it
 *
 * Returns: %TRUE when both markers exist in order
 */
gboolean
lf_mw_animation_find_marker_range(
	LfMwAnimation *self,
	const gchar   *group,
	const gchar   *start_event,
	const gchar   *stop_event,
	gfloat        *out_start,
	gfloat        *out_stop
);

/**
 * lf_mw_animation_get_track_count:
 * @self: an #LfMwAnimation
 *
 * Returns: the number of tracks
 */
guint
lf_mw_animation_get_track_count(LfMwAnimation *self);

/**
 * lf_mw_animation_get_track_name:
 * @self: an #LfMwAnimation
 * @track: a track index
 *
 * Returns: (transfer none) (nullable): the node the track drives
 */
const gchar *
lf_mw_animation_get_track_name(
	LfMwAnimation *self,
	guint          track
);

/**
 * lf_mw_animation_find_track:
 * @self: an #LfMwAnimation
 * @name: a node name, any case
 *
 * Returns: the track index, or -1
 */
gint
lf_mw_animation_find_track(
	LfMwAnimation *self,
	const gchar   *name
);

/**
 * lf_mw_animation_get_track_keys:
 * @self: an #LfMwAnimation
 * @track: a track index
 * @out_rotations: (out) (optional): rotation key count (per axis for
 *   XYZ rotations: the largest)
 * @out_translations: (out) (optional): translation key count
 * @out_scales: (out) (optional): scale key count
 *
 * Returns: the channels the track animates
 */
LfMwChannels
lf_mw_animation_get_track_keys(
	LfMwAnimation *self,
	guint          track,
	guint         *out_rotations,
	guint         *out_translations,
	guint         *out_scales
);

/**
 * lf_mw_animation_get_track_rotation_type:
 * @self: an #LfMwAnimation
 * @track: a track index
 *
 * Returns: how the track's rotations are stored and interpolated
 */
LfMwKeyType
lf_mw_animation_get_track_rotation_type(
	LfMwAnimation *self,
	guint          track
);

/**
 * lf_mw_animation_sample:
 * @self: an #LfMwAnimation
 * @track: a track index
 * @time: seconds
 * @out_translation: (out caller-allocates) (array fixed-size=3) (optional):
 *   the translation
 * @out_rotation: (out caller-allocates) (array fixed-size=4) (optional):
 *   the rotation quaternion, w x y z, unit length
 * @out_scale: (out) (optional): the uniform scale
 *
 * Evaluates the track at @time.  Outputs for channels the track does
 * not animate are left untouched.
 *
 * Returns: the channels written
 */
LfMwChannels
lf_mw_animation_sample(
	LfMwAnimation *self,
	guint          track,
	gfloat         time,
	gfloat        *out_translation,
	gfloat        *out_rotation,
	gfloat        *out_scale
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfMwAnimation, lf_mw_animation_unref)

G_END_DECLS

#endif /* LF_MW_ANIMATION_H */
