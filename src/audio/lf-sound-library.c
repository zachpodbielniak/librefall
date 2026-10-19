/*
 * lf-sound-library.c - DAGGER.SND sound effects by clip index
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U3.8 (audio).  Clip indices are DAGGER.SND record indices, the values
 * of Daggerfall Unity's SoundClips enum; the lookup order (mod override,
 * then the archive) and the id-to-index mapping follow DFU's
 * SoundReader.GetAudioClip() / GetSoundIndex() (MIT, Copyright (C)
 * 2009-2023 Daggerfall Workshop, original author Gavin Clayton).  See
 * docs/audio/sound-library.org.
 */

#include "librefall.h"

#include <string.h>

struct _LfSoundLibrary {
	GObject     parent_instance;

	LfVfs      *vfs;     /* owned: DAGGER.SND and the mod overlays */
	LfSndFile  *snd;     /* owned */
	GHashTable *cache;   /* GINT_TO_POINTER(clip) -> GBytes (WAV image) */
	GHashTable *named;   /* name -> GINT_TO_POINTER(clip + 1), 0 + 1 = missing */
	GPtrArray  *names;   /* clip - LF_SOUND_CLIP_NAMED_BASE -> name (owned by named) */
};

G_DEFINE_FINAL_TYPE(LfSoundLibrary, lf_sound_library, G_TYPE_OBJECT)

static void
lf_sound_library_dispose(GObject *object)
{
	LfSoundLibrary *self;

	self = LF_SOUND_LIBRARY(object);
	g_clear_pointer(&self->cache, g_hash_table_unref);
	g_clear_pointer(&self->names, g_ptr_array_unref);
	g_clear_pointer(&self->named, g_hash_table_unref);
	g_clear_object(&self->snd);
	g_clear_object(&self->vfs);
	G_OBJECT_CLASS(lf_sound_library_parent_class)->dispose(object);
}

static void
lf_sound_library_class_init(LfSoundLibraryClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_sound_library_dispose;
}

static void
lf_sound_library_init(LfSoundLibrary *self)
{
	self->cache = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL,
	                                    (GDestroyNotify)g_bytes_unref);
	self->named = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->names = g_ptr_array_new();
}

/* ---------------------------------------------------------------- */
/* WAV images                                                         */
/* ---------------------------------------------------------------- */

static guint32
rd32(const guint8 *p)
{
	return (guint32)p[0] | ((guint32)p[1] << 8) | ((guint32)p[2] << 16) | ((guint32)p[3] << 24);
}

static guint16
rd16(const guint8 *p)
{
	return (guint16)((guint16)p[0] | ((guint16)p[1] << 8));
}

/*
 * wav_scan:
 * Walks the RIFF chunks of a WAV image.  On success @out_byte_rate is
 * the fmt chunk's bytes per second (PCM only) and @out_data_size the
 * data chunk's length, clipped to what the image really holds.
 * Returns FALSE for anything that is not a PCM WAV with both chunks.
 */
static gboolean
wav_scan(
	const guint8 *data,
	gsize         size,
	guint32      *out_byte_rate,
	guint32      *out_data_size
){
	gsize offset;
	gboolean have_fmt;
	gboolean have_data;
	guint32 byte_rate;
	guint32 data_size;

	if (data == NULL || size < 12 || memcmp(data, "RIFF", 4) != 0 || memcmp(data + 8, "WAVE", 4) != 0)
		return FALSE;

	have_fmt = FALSE;
	have_data = FALSE;
	byte_rate = 0;
	data_size = 0;

	/* chunks: 4-byte tag, 4-byte length, payload padded to even size */
	offset = 12;
	while (offset + 8 <= size && !(have_fmt && have_data)) {
		guint32 length;
		gsize payload;

		length = rd32(data + offset + 4);
		payload = offset + 8;

		if (memcmp(data + offset, "fmt ", 4) == 0) {
			if (length < 16 || payload + 16 > size)
				return FALSE;
			/* format 1 = PCM; anything compressed has no plain byte rate */
			if (rd16(data + payload) != 1)
				return FALSE;
			byte_rate = rd32(data + payload + 8);
			have_fmt = TRUE;
		} else if (memcmp(data + offset, "data", 4) == 0) {
			data_size = (guint32)MIN((gsize)length, size - payload);
			have_data = TRUE;
		}

		if ((gsize)length > size - payload)
			break;
		offset = payload + (gsize)length + (gsize)(length & 1u);
	}

	if (!have_fmt || !have_data || byte_rate == 0)
		return FALSE;
	if (out_byte_rate != NULL)
		*out_byte_rate = byte_rate;
	if (out_data_size != NULL)
		*out_data_size = data_size;
	return TRUE;
}

/* lf_sound_wav_get_duration: data bytes over bytes per second */
gdouble
lf_sound_wav_get_duration(GBytes *wav)
{
	const guint8 *data;
	gsize size;
	guint32 byte_rate;
	guint32 data_size;

	g_return_val_if_fail(wav != NULL, 0.0);

	data = (const guint8 *)g_bytes_get_data(wav, &size);
	if (!wav_scan(data, size, &byte_rate, &data_size))
		return 0.0;
	return (gdouble)data_size / (gdouble)byte_rate;
}

/* ---------------------------------------------------------------- */
/* LfSoundLibrary                                                     */
/* ---------------------------------------------------------------- */

/*
 * lf_sound_library_new:
 * Maps DAGGER.SND (any case) from the VFS's ARENA2.  A missing file is
 * LF_ERROR_NOT_FOUND (the game runs silent); a file that is not a
 * valid sound archive is LF_ERROR_INVALID_DATA.
 */
LfSoundLibrary *
lf_sound_library_new(
	LfVfs   *vfs,
	GError **error
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) local = NULL;
	LfSndFile *snd;
	LfSoundLibrary *self;

	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	bytes = lf_vfs_map_arena2(vfs, "DAGGER.SND", error);
	if (bytes == NULL)
		return NULL;

	snd = lf_snd_file_new_from_bytes(bytes, &local);
	if (snd == NULL) {
		/* whatever the archive reader said, the data is the problem */
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "DAGGER.SND: %s", local != NULL ? local->message : "unreadable");
		return NULL;
	}

	self = (LfSoundLibrary *)g_object_new(LF_TYPE_SOUND_LIBRARY, NULL);
	self->vfs = (LfVfs *)g_object_ref(vfs);
	self->snd = snd;
	return self;
}

guint
lf_sound_library_get_count(LfSoundLibrary *self)
{
	g_return_val_if_fail(LF_IS_SOUND_LIBRARY(self), 0);

	return lf_snd_file_get_count(self->snd);
}

LfSndFile *
lf_sound_library_get_snd_file(LfSoundLibrary *self)
{
	g_return_val_if_fail(LF_IS_SOUND_LIBRARY(self), NULL);

	return self->snd;
}

/* DFU SoundReader.GetSoundIndex(): first record with the id */
gint
lf_sound_library_get_clip_for_id(
	LfSoundLibrary *self,
	guint32         id
){
	g_return_val_if_fail(LF_IS_SOUND_LIBRARY(self), LF_SOUND_CLIP_NONE);

	return lf_snd_file_get_record_index(self->snd, id);
}

/* the loose file of a named clip: Sound/<name>.wav, then .ogg, then .mp3 */
static gchar *
find_named_file(
	LfSoundLibrary  *self,
	const gchar     *name,
	const gchar    **out_owner
){
	g_autofree gchar *wav = NULL;
	g_autofree gchar *ogg = NULL;
	g_autofree gchar *mp3 = NULL;
	const gchar *candidates[4];

	wav = g_strdup_printf(LF_DFU_SOUND_DIR "/%s.wav", name);
	ogg = g_strdup_printf(LF_DFU_SOUND_DIR "/%s.ogg", name);
	mp3 = g_strdup_printf(LF_DFU_SOUND_DIR "/%s.mp3", name);
	candidates[0] = wav;
	candidates[1] = ogg;
	candidates[2] = mp3;
	candidates[3] = NULL;
	return lf_vfs_find_override_first(self->vfs, candidates, out_owner, NULL);
}

/*
 * find_override:
 * The replacement of a clip: Sound/<ClipName>.wav|.ogg,
 * sound/<index>.wav; a named clip's own file.
 */
static gchar *
find_override(
	LfSoundLibrary  *self,
	gint             clip,
	const gchar    **out_owner
){
	if (clip >= LF_SOUND_CLIP_NAMED_BASE) {
		const gchar *name;

		name = lf_sound_library_get_clip_file_name(self, clip);
		if (out_owner != NULL)
			*out_owner = NULL;
		return name != NULL ? find_named_file(self, name, out_owner) : NULL;
	}
	return lf_dfu_find_sound(self->vfs, clip, out_owner);
}

/*
 * lf_sound_library_find_named_clip:
 * The registry keeps every name it was asked for: a found one maps to
 * its clip index (+1, so 0 is free for "not asked"), a missing one to 1
 * (clip 0 + 1 is never a named clip), until the cache is cleared.
 */
gint
lf_sound_library_find_named_clip(
	LfSoundLibrary *self,
	const gchar    *name
){
	g_autofree gchar *path = NULL;
	gpointer known;
	gchar *key;
	gint clip;

	g_return_val_if_fail(LF_IS_SOUND_LIBRARY(self), LF_SOUND_CLIP_NONE);
	g_return_val_if_fail(name != NULL, LF_SOUND_CLIP_NONE);

	if (name[0] == '\0' || strchr(name, '/') != NULL || strstr(name, "..") != NULL)
		return LF_SOUND_CLIP_NONE;
	known = g_hash_table_lookup(self->named, name);
	if (known != NULL)
		return GPOINTER_TO_INT(known) > 1 ? GPOINTER_TO_INT(known) - 1 : LF_SOUND_CLIP_NONE;

	key = g_strdup(name);
	path = find_named_file(self, name, NULL);
	if (path == NULL) {
		g_hash_table_insert(self->named, key, GINT_TO_POINTER(1));
		return LF_SOUND_CLIP_NONE;
	}
	/* found names stay registered (their index never changes) */
	clip = LF_SOUND_CLIP_NAMED_BASE + (gint)self->names->len;
	g_ptr_array_add(self->names, key);
	g_hash_table_insert(self->named, key, GINT_TO_POINTER(clip + 1));
	return clip;
}

/* the synthesizable families: pack name -> foley kind */
static const struct {
	const gchar  *family;
	LrgFoleyKind  kind;
} generated_families[] = {
	{ "sfx_footstep_dirt", LRG_FOLEY_FOOTSTEP_DIRT },
	{ "sfx_footstep_stone", LRG_FOLEY_FOOTSTEP_STONE },
	{ "sfx_footstep_wood", LRG_FOLEY_FOOTSTEP_WOOD },
	{ "sfx_footstep_grass", LRG_FOLEY_FOOTSTEP_GRASS },
	{ "sfx_footstep_crunchy-grass", LRG_FOLEY_FOOTSTEP_GRAVEL },
	{ "sfx_footstep_mud", LRG_FOLEY_FOOTSTEP_MUD },
	{ "sfx_footstep_crunchy-grass-wet", LRG_FOLEY_FOOTSTEP_SNOW },
	{ "sfx_footstep_water", LRG_FOLEY_FOOTSTEP_WATER },
	{ "sfx_footstep_armor_light", LRG_FOLEY_ARMOR_CLINK }
};

/*
 * parse_generated:
 * "<family>_<digits>" (with or without the leading ~) to its kind and
 * take; FALSE for anything else.
 */
static gboolean
parse_generated(
	const gchar  *name,
	LrgFoleyKind *out_kind,
	guint        *out_variant
){
	const gchar *underscore;
	g_autofree gchar *family = NULL;
	gchar *end;
	guint64 variant;
	guint i;

	if (name[0] == '~')
		name++;
	underscore = strrchr(name, '_');
	if (underscore == NULL || underscore[1] == '\0')
		return FALSE;
	variant = g_ascii_strtoull(underscore + 1, &end, 10);
	if (*end != '\0' || variant > 9999)
		return FALSE;
	family = g_strndup(name, (gsize)(underscore - name));
	for (i = 0; i < G_N_ELEMENTS(generated_families); i++) {
		if (g_str_equal(family, generated_families[i].family)) {
			*out_kind = generated_families[i].kind;
			*out_variant = (guint)variant;
			return TRUE;
		}
	}
	return FALSE;
}

gint
lf_sound_library_find_generated_clip(
	LfSoundLibrary *self,
	const gchar    *name
){
	g_autofree gchar *tilde = NULL;
	LrgFoleyKind kind;
	guint variant;
	gpointer known;
	gchar *key;
	gint clip;

	g_return_val_if_fail(LF_IS_SOUND_LIBRARY(self), LF_SOUND_CLIP_NONE);
	g_return_val_if_fail(name != NULL, LF_SOUND_CLIP_NONE);

	if (!parse_generated(name, &kind, &variant))
		return LF_SOUND_CLIP_NONE;
	tilde = g_strconcat("~", name, NULL);
	known = g_hash_table_lookup(self->named, tilde);
	if (known != NULL)
		return GPOINTER_TO_INT(known) - 1;
	key = g_strdup(tilde);
	clip = LF_SOUND_CLIP_NAMED_BASE + (gint)self->names->len;
	g_ptr_array_add(self->names, key);
	g_hash_table_insert(self->named, key, GINT_TO_POINTER(clip + 1));
	return clip;
}

const gchar *
lf_sound_library_get_clip_file_name(
	LfSoundLibrary *self,
	gint            clip
){
	g_return_val_if_fail(LF_IS_SOUND_LIBRARY(self), NULL);

	if (clip < LF_SOUND_CLIP_NAMED_BASE || (guint)(clip - LF_SOUND_CLIP_NAMED_BASE) >= self->names->len)
		return NULL;
	return (const gchar *)g_ptr_array_index(self->names, clip - LF_SOUND_CLIP_NAMED_BASE);
}

gboolean
lf_sound_library_has_override(
	LfSoundLibrary *self,
	gint            clip
){
	g_autofree gchar *path = NULL;

	g_return_val_if_fail(LF_IS_SOUND_LIBRARY(self), FALSE);

	if (clip < 0)
		return FALSE;
	path = find_override(self, clip, NULL);
	return path != NULL;
}

/*
 * load_override:
 * A pack's or mod's replacement clip.  An unreadable, non-PCM or
 * undecodable file is a warning and the original clip is used (as the
 * asset replacements do).
 */
static GBytes *
load_override(
	LfSoundLibrary *self,
	gint            clip
){
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;
	gchar *contents;
	gsize length;
	const gchar *owner;

	owner = NULL;
	path = find_override(self, clip, &owner);
	if (path == NULL)
		return NULL;

	contents = NULL;
	if (!g_file_get_contents(path, &contents, &length, &error)) {
		g_warning("sound: override %s (from %s) is unreadable: %s; using the original",
		          path, owner != NULL ? owner : "?", error->message);
		return NULL;
	}
	/* an Ogg Vorbis clip becomes the PCM WAV image the mixer takes */
	if (g_str_has_suffix(path, ".ogg") || g_str_has_suffix(path, ".OGG")) {
		g_autoptr(GBytes) ogg = NULL;
		GBytes *converted;

		ogg = g_bytes_new_take(contents, length);
		converted = lf_ogg_vorbis_to_wav(ogg, &error);
		if (converted == NULL) {
			g_warning("sound: replacement %s (from %s): %s; using the original",
			          path, owner != NULL ? owner : "?", error->message);
			return NULL;
		}
		g_debug("sound: clip %d from %s (%s)", clip, path, owner != NULL ? owner : "?");
		return converted;
	}
	/* an MPEG audio clip (Immersive Footsteps') likewise, gaps G8 */
	if (g_str_has_suffix(path, ".mp3") || g_str_has_suffix(path, ".MP3")) {
		g_autoptr(GBytes) mpeg = NULL;
		GBytes *converted;

		mpeg = g_bytes_new_take(contents, length);
		converted = lf_mp3_to_wav(mpeg, &error);
		if (converted == NULL) {
			g_warning("sound: replacement %s (from %s): %s; using the original",
			          path, owner != NULL ? owner : "?", error->message);
			return NULL;
		}
		g_debug("sound: clip %d from %s (%s)", clip, path, owner != NULL ? owner : "?");
		return converted;
	}
	if (!wav_scan((const guint8 *)contents, length, NULL, NULL)) {
		g_warning("sound: override %s (from %s) is not a PCM WAV file; using the original",
		          path, owner != NULL ? owner : "?");
		g_free(contents);
		return NULL;
	}

	g_debug("sound: clip %d from %s (%s)", clip, path, owner != NULL ? owner : "?");
	return g_bytes_new_take(contents, length);
}

/*
 * lf_sound_library_get_wav:
 * Cached: override first, then the archive record converted to a WAV
 * image by lf_snd_file_get_wav() (8-bit mono 11025 Hz).
 */
GBytes *
lf_sound_library_get_wav(
	LfSoundLibrary  *self,
	gint             clip,
	GError         **error
){
	GBytes *wav;

	g_return_val_if_fail(LF_IS_SOUND_LIBRARY(self), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (clip < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no sound clip %d", clip);
		return NULL;
	}

	wav = (GBytes *)g_hash_table_lookup(self->cache, GINT_TO_POINTER(clip));
	if (wav != NULL)
		return g_bytes_ref(wav);

	wav = load_override(self, clip);
	if (wav == NULL && clip >= LF_SOUND_CLIP_NAMED_BASE) {
		/* a generated clip (its name starts with ~): made by code */
		const gchar *name;
		LrgFoleyKind kind;
		guint variant;

		name = lf_sound_library_get_clip_file_name(self, clip);
		if (name != NULL && name[0] == '~' && parse_generated(name, &kind, &variant)) {
			g_autoptr(GError) made = NULL;

			wav = lrg_foley_synthesize(kind, variant, 0, &made);
			if (wav == NULL) {
				g_propagate_error(error, g_steal_pointer(&made));
				return NULL;
			}
		}
	}
	if (wav == NULL) {
		if ((guint)clip >= lf_snd_file_get_count(self->snd)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
			            "DAGGER.SND has %u clips, no clip %d",
			            lf_snd_file_get_count(self->snd), clip);
			return NULL;
		}
		wav = lf_snd_file_get_wav(self->snd, (guint)clip, error);
		if (wav == NULL)
			return NULL;
	}

	g_hash_table_insert(self->cache, GINT_TO_POINTER(clip), g_bytes_ref(wav));
	return wav;
}

gdouble
lf_sound_library_get_duration(
	LfSoundLibrary *self,
	gint            clip
){
	g_autoptr(GBytes) wav = NULL;

	g_return_val_if_fail(LF_IS_SOUND_LIBRARY(self), 0.0);

	wav = lf_sound_library_get_wav(self, clip, NULL);
	if (wav == NULL)
		return 0.0;
	return lf_sound_wav_get_duration(wav);
}

/* a name remembered as missing */
static gboolean
is_missing_name(
	gpointer key,
	gpointer value,
	gpointer user_data
){
	(void)key;
	(void)user_data;
	return GPOINTER_TO_INT(value) == 1;
}

/* the WAV images, and the names remembered as missing (found ones keep
 * their clip index for good) */
void
lf_sound_library_clear_cache(LfSoundLibrary *self)
{
	g_return_if_fail(LF_IS_SOUND_LIBRARY(self));

	g_hash_table_remove_all(self->cache);
	g_hash_table_foreach_remove(self->named, is_missing_name, NULL);
}
