/*
 * lf-animal-sounds.c - the animals' sounds near the player
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.8 (docs/audio/animals.org).  Ported from Daggerfall Unity
 * (MIT License, Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity):
 * Utility/GameObjectHelper.cs (AddAnimalAudioSource: the record -> call
 * table, animalSoundMaxDistance) and Internal/DaggerfallAudioSource.cs
 * (PlayRandomlyIfPlayerNear: every classic update, a roll of the classic
 * random number at most 100 plays), by way of Daggerfall Online's
 * animalAmbience.js (MIT).  See docs/licenses.org.
 *
 * Deviation: DFU rolls with its classic DFRandom stream shared by the
 * game; librefall uses the animals' own LfRandom seeded from the
 * session's seed, so adding the animals changes no other random stream.
 */

#include "librefall.h"
#include "world/lf-scene-private.h"

#include <string.h>

#define ANIMALS_DATA_KEY   "lf-animal-sounds"
#define ANIMALS_HOOK_OWNER "animal-sounds"

/* DAGGER.SND clips (SoundClips.AnimalHorse ..) */
#define CLIP_HORSE (99)
#define CLIP_DOG   (100)
#define CLIP_CAT   (101)
#define CLIP_PIG   (102)
#define CLIP_COW   (103)

/* the classic random number's range (DFRandom.rand: 0 .. 0x7fff) */
#define CLASSIC_RAND_MAX (0x8000)

struct _LfAnimalSounds {
	GObject    parent_instance;

	LfRandom  *random;      /* owned */
	gdouble    timer;
	guint      played;
	LfSession *session;     /* weak */
	LfHookBus *hooks;       /* owned, nullable */
	gchar     *owner;       /* this instance's hook owner: sessions share a bus */
};

G_DEFINE_FINAL_TYPE(LfAnimalSounds, lf_animal_sounds, G_TYPE_OBJECT)

gint
lf_animal_sound_for_record(guint record)
{
	/* AddAnimalAudioSource: 2 (the camel) and 11 (the seagull) are mute */
	switch (record) {
	case 0:
	case 1:
		return CLIP_HORSE;
	case 3:
	case 4:
		return CLIP_COW;
	case 5:
	case 6:
		return CLIP_PIG;
	case 7:
	case 8:
		return CLIP_CAT;
	case 9:
	case 10:
		return CLIP_DOG;
	default:
		return -1;
	}
}

gboolean
lf_animal_sound_is_animal_clip(gint clip)
{
	return clip >= CLIP_HORSE && clip <= CLIP_COW;
}

static void
lf_animal_sounds_dispose(GObject *object)
{
	LfAnimalSounds *self;

	self = LF_ANIMAL_SOUNDS(object);
	if (self->hooks != NULL) {
		lf_hook_bus_disconnect_owner(self->hooks, self->owner);
		g_clear_object(&self->hooks);
	}
	g_clear_pointer(&self->owner, g_free);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	g_clear_object(&self->random);
	G_OBJECT_CLASS(lf_animal_sounds_parent_class)->dispose(object);
}

static void
lf_animal_sounds_class_init(LfAnimalSoundsClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_animal_sounds_dispose;
}

static void
lf_animal_sounds_init(LfAnimalSounds *self)
{
	(void)self;
}

LfAnimalSounds *
lf_animal_sounds_new(guint64 seed)
{
	LfAnimalSounds *self;

	self = (LfAnimalSounds *)g_object_new(LF_TYPE_ANIMAL_SOUNDS, NULL);
	/* a stream of its own: the animals never move another system's */
	self->random = lf_random_new(seed ^ G_GUINT64_CONSTANT(0x416e696d616c73));
	return self;
}

/*
 * The animals of a scene (U14.10): the flats of archive 201 with a call,
 * found once per scene content (a scene holds up to 10^5 flats, and the
 * tick runs sixteen times a second), kept on the scene itself as object
 * data: x, y, z (scene space) and the clip, four floats each.  Any change
 * of the scene's flats (lf_scene_get_content_serial()) finds them again.
 */
#define ANIMAL_CACHE_KEY "lf-animal-sounds-cache"

typedef struct {
	guint   serial;
	guint   flats;
	GArray *animals;   /* gfloat, four per animal */
} AnimalCache;

static void
animal_cache_free(gpointer data)
{
	AnimalCache *cache;

	cache = (AnimalCache *)data;
	g_array_unref(cache->animals);
	g_free(cache);
}

/* the scene's animals, rebuilt when its flats changed */
static const GArray *
scene_animals(LfScene *scene)
{
	AnimalCache *cache;
	guint i;

	cache = (AnimalCache *)g_object_get_data(G_OBJECT(scene), ANIMAL_CACHE_KEY);
	if (cache != NULL && cache->serial == lf_scene_get_content_serial(scene) &&
	    cache->flats == lf_scene_get_flat_count(scene))
		return cache->animals;
	if (cache == NULL) {
		cache = g_new0(AnimalCache, 1);
		cache->animals = g_array_new(FALSE, FALSE, sizeof(gfloat));
		g_object_set_data_full(G_OBJECT(scene), ANIMAL_CACHE_KEY, cache, animal_cache_free);
	}
	g_array_set_size(cache->animals, 0);
	for (i = 0; i < lf_scene_get_flat_count(scene); i++) {
		guint archive;
		guint record;
		gfloat at[4];
		gint clip;

		if (!lf_scene_get_flat(scene, i, &archive, &record, at) ||
		    archive != LF_ANIMAL_SOUNDS_ARCHIVE || (clip = lf_animal_sound_for_record(record)) < 0)
			continue;
		at[3] = (gfloat)clip;
		g_array_append_vals(cache->animals, at, 4);
	}
	cache->serial = lf_scene_get_content_serial(scene);
	cache->flats = lf_scene_get_flat_count(scene);
	return cache->animals;
}

/* the animals of one scene whose positions are @origin + the flat's */
static void
collect_scene(
	LfScene      *scene,
	const gfloat *origin,
	const gfloat *feet,
	GArray       *out
){
	const GArray *animals;
	guint i;

	animals = scene_animals(scene);
	for (i = 0; i + 3 < animals->len; i += 4) {
		gfloat at[4];
		gfloat dx;
		gfloat dy;
		gfloat dz;

		memcpy(at, &g_array_index(animals, gfloat, i), sizeof(at));
		at[0] += origin[0];
		at[1] += origin[1];
		at[2] += origin[2];
		dx = at[0] - feet[0];
		dy = at[1] - feet[1];
		dz = at[2] - feet[2];
		if (dx * dx + dy * dy + dz * dz > LF_ANIMAL_SOUNDS_MAX_DISTANCE * LF_ANIMAL_SOUNDS_MAX_DISTANCE)
			continue;
		g_array_append_vals(out, at, 4);
	}
}

gfloat *
lf_animal_sounds_collect(
	LfSession *session,
	guint     *n_floats
){
	static const gfloat zero[3] = { 0.0f, 0.0f, 0.0f };
	GArray *out;
	LfWorld *world;
	gfloat feet[3];

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(n_floats != NULL, NULL);

	*n_floats = 0;
	world = lf_session_get_world(session);
	if (world == NULL || lf_world_get_space(world) == LF_SPACE_NONE)
		return NULL;
	lf_session_get_player_position(session, feet);
	out = g_array_new(FALSE, FALSE, sizeof(gfloat));
	if (lf_world_get_space(world) == LF_SPACE_EXTERIOR) {
		g_autoptr(GArray) pixels = NULL;
		LfOverworld *overworld;
		guint p;

		overworld = lf_world_get_overworld(world);
		pixels = overworld != NULL ? lf_overworld_list_pixels(overworld) : NULL;
		for (p = 0; pixels != NULL && p < pixels->len; p++) {
			const LfMapPixel *pixel;
			LfScene *scene;
			gfloat origin[3];

			pixel = &g_array_index(pixels, LfMapPixel, p);
			scene = lf_overworld_get_pixel_scene(overworld, pixel->x, pixel->y);
			if (scene != NULL && lf_overworld_get_pixel_scene_origin(overworld, pixel->x, pixel->y, origin))
				collect_scene(scene, origin, feet, out);
		}
	} else if (lf_world_get_scene(world) != NULL) {
		collect_scene(lf_world_get_scene(world), zero, feet, out);
	}
	if (out->len == 0) {
		g_array_unref(out);
		return NULL;
	}
	*n_floats = out->len;
	return (gfloat *)(gpointer)g_array_free(out, FALSE);
}

guint
lf_animal_sounds_update(
	LfAnimalSounds *self,
	LfSession      *session,
	gdouble         delta
){
	guint played;

	g_return_val_if_fail(LF_IS_ANIMAL_SOUNDS(self), 0);
	g_return_val_if_fail(LF_IS_SESSION(session), 0);

	played = 0;
	if (delta <= 0.0)
		return 0;
	self->timer += delta;
	while (self->timer >= LF_ANIMAL_SOUNDS_TICK) {
		g_autofree gfloat *animals = NULL;
		guint n_floats;
		guint i;

		self->timer -= LF_ANIMAL_SOUNDS_TICK;
		animals = lf_animal_sounds_collect(session, &n_floats);
		for (i = 0; animals != NULL && i + 3 < n_floats; i += 4) {
			if (lf_random_range(self->random, 0, CLASSIC_RAND_MAX) > LF_ANIMAL_SOUNDS_CHANCE)
				continue;
			lf_session_play_sound(session, (gint)animals[i + 3], &animals[i], 1.0f);
			played++;
		}
	}
	self->played += played;
	return played;
}

guint
lf_animal_sounds_get_played_count(LfAnimalSounds *self)
{
	g_return_val_if_fail(LF_IS_ANIMAL_SOUNDS(self), 0);
	return self->played;
}

static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	LfAnimalSounds *self;

	self = LF_ANIMAL_SOUNDS(user_data);
	if (self->session != NULL)
		lf_animal_sounds_update(self, self->session, lf_hook_event_get_double(event, "delta", 0.0));
	return FALSE;
}

LfAnimalSounds *
lf_animal_sounds_attach(LfSession *session)
{
	LfAnimalSounds *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_animal_sounds_get_for_session(session);
	if (self != NULL)
		return self;
	self = lf_animal_sounds_new(lf_session_get_seed(session));
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), ANIMALS_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->owner = g_strdup_printf("%s:%p", ANIMALS_HOOK_OWNER, (gpointer)self);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_POST_UPDATE, self->owner, on_post_update,
		                         self, NULL, 0);
	}
	return self;
}

LfAnimalSounds *
lf_animal_sounds_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfAnimalSounds *)g_object_get_data(G_OBJECT(session), ANIMALS_DATA_KEY);
}
