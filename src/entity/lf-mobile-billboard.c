/*
 * lf-mobile-billboard.c - directional, animated enemy sprites
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ports Daggerfall Unity's DaggerfallMobileUnit and MobileUnit (MIT):
 * the per-state animation tables of EnemyBasics (five stored records,
 * three of eight views mirrored, with the ghost/wraith, rat, female
 * thief, slaughterfish and seducer exceptions), the AnimateEnemy frame
 * loop (attack frame sequences with their hit frame, one-shot states
 * returning to idle, bouncing loops), UpdateOrientation's choice of the
 * view from the angle between the enemy's heading and the viewer, and
 * corpses.
 *
 * The animation runs from lf_mobile_billboard_update() with an
 * accumulator, never wall-clock time.  Where DFU measures a state's
 * length in frames of the record the viewer sees, librefall uses the
 * front view's record so the simulation is independent of the camera.
 *
 * Portions ported from Daggerfall Unity (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop); see docs/licenses.org
 * and docs/entity/billboards.org.
 */

#include "librefall.h"
#include "entity/lf-entity-private.h"
#include "world/lf-lighting-private.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

/* DFU EnemyBasics animation speeds, frames per second */
#define MOVE_FPS           (6.0f)
#define FLY_FPS            (10.0f)
#define PRIMARY_ATTACK_FPS (10.0f)
#define HURT_FPS           (4.0f)
#define IDLE_FPS           (4.0f)
#define RANGED_FPS         (10.0f)

/* the special mobile ids DaggerfallMobileUnit tests */
#define MOBILE_RAT            (0)
#define MOBILE_SLAUGHTERFISH  (11)
#define MOBILE_GHOST          (18)
#define MOBILE_GIANT_SCORPION (20)
#define MOBILE_WRAITH         (23)
#define MOBILE_DAEDRA_SEDUCER (29)

/* the female thief's archive (DFU FemaleThiefIdleAnims) */
#define FEMALE_THIEF_TEXTURE (483)

/* one view of a state: TEXTURE record and mirror flag */
typedef struct {
	gint     record;
	gboolean flip;
} ViewAnim;

/* the eight views of the state playing, DFU MobileAnimation[] */
typedef struct {
	ViewAnim views[LF_MOBILE_BILLBOARD_ORIENTATIONS];
	gfloat   fps;
	gboolean bounce;
} StateAnims;

struct _LfMobileBillboard {
	GObject            parent_instance;

	LfMobileEnemy     *definition;   /* owned copy */
	LfMobileGender     gender;
	LfMobileState      state;
	gboolean           corpse;

	/* sprite archive facts (lf_mobile_billboard_set_records) */
	GArray            *frame_counts; /* guint per record */
	GArray            *sizes;        /* gfloat pairs per record */
	gfloat             corpse_size[2];

	/* the animation */
	StateAnims         anims;
	const gint        *sequence;     /* frame list of attack-like states, NULL otherwise */
	guint              n_sequence;
	guint              iterator;     /* next index of @sequence */
	gint               frame;
	gboolean           reversed;     /* bouncing loop running backwards */
	gfloat             timer;        /* seconds since the last frame step */
	gboolean           transformed;  /* seducer finished its transformation */

	/* M11 (U11.2): a special foe's size and glow, Meaner Monsters' size */
	gfloat             scale;        /* 1: the record's own size */
	gboolean           highlighted;
	gfloat             highlight[3]; /* the glow's colour, 0 .. 1 */

	/* M11 (U11.5): the hit flash */
	gfloat             flash_left;   /* seconds, 0 none */
	gfloat             flash[3];     /* its colour, 0 .. 1 */

	/* presentation */
	LrgBillboardBatch *batch;        /* one quad, created on first draw */
	LrgBillboardBatch *outline;      /* G9: the wind-up's four-quad outline, on first need */
	LrgBillboardBatch *glow;         /* a pack's _Emission map over the lit sprite, on first need */
	gboolean           warned;       /* missing texture logged once */

	/* M12 (U12.2): a telegraphed blow's tell, 0 .. 1 */
	gfloat             tell;
};

G_DEFINE_FINAL_TYPE(LfMobileBillboard, lf_mobile_billboard, G_TYPE_OBJECT)

enum {
	SIGNAL_ATTACK_FRAME,
	SIGNAL_ANIMATION_DONE,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_mobile_billboard_dispose(GObject *object)
{
	g_clear_object(&LF_MOBILE_BILLBOARD(object)->batch);
	g_clear_object(&LF_MOBILE_BILLBOARD(object)->outline);
	g_clear_object(&LF_MOBILE_BILLBOARD(object)->glow);
	G_OBJECT_CLASS(lf_mobile_billboard_parent_class)->dispose(object);
}

static void
lf_mobile_billboard_finalize(GObject *object)
{
	LfMobileBillboard *self;

	self = LF_MOBILE_BILLBOARD(object);
	g_clear_pointer(&self->definition, lf_mobile_enemy_free);
	g_array_unref(self->frame_counts);
	g_array_unref(self->sizes);
	G_OBJECT_CLASS(lf_mobile_billboard_parent_class)->finalize(object);
}

static void
lf_mobile_billboard_class_init(LfMobileBillboardClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_mobile_billboard_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_mobile_billboard_finalize;

	/**
	 * LfMobileBillboard::attack-frame:
	 * @billboard: the billboard
	 * @state: the #LfMobileState playing
	 *
	 * The attack lands now.
	 */
	signals[SIGNAL_ATTACK_FRAME] = g_signal_new("attack-frame", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_MOBILE_STATE);

	/**
	 * LfMobileBillboard::animation-done:
	 * @billboard: the billboard
	 * @state: the one-shot #LfMobileState that ended
	 */
	signals[SIGNAL_ANIMATION_DONE] = g_signal_new("animation-done", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_MOBILE_STATE);
}

static void
lf_mobile_billboard_init(LfMobileBillboard *self)
{
	self->state = LF_MOBILE_STATE_IDLE;
	self->frame_counts = g_array_new(FALSE, TRUE, sizeof(guint));
	self->sizes = g_array_new(FALSE, TRUE, sizeof(gfloat));
	self->corpse_size[0] = LF_MOBILE_BILLBOARD_DEFAULT_WIDTH;
	self->corpse_size[1] = LF_MOBILE_BILLBOARD_DEFAULT_WIDTH * 0.5f;
}

/* ------------------------------------------------------------------ */
/* Animation tables (DFU EnemyBasics + DaggerfallMobileUnit.GetStateAnims) */

/* the standard table: records base + 0..4, views 5..7 mirror 3..1 */
static void
standard_views(
	StateAnims *anims,
	gint        base
){
	static const gint offsets[LF_MOBILE_BILLBOARD_ORIENTATIONS] = { 0, 1, 2, 3, 4, 3, 2, 1 };
	guint i;

	for (i = 0; i < LF_MOBILE_BILLBOARD_ORIENTATIONS; i++) {
		anims->views[i].record = base + offsets[i];
		anims->views[i].flip = i >= 5;
	}
}

/* every view the same record (seducer: front-facing only) */
static void
single_view(
	StateAnims *anims,
	gint        record
){
	guint i;

	for (i = 0; i < LF_MOBILE_BILLBOARD_ORIENTATIONS; i++) {
		anims->views[i].record = record;
		anims->views[i].flip = FALSE;
	}
}

/* explicit flips over the standard records */
static void
flipped_views(
	StateAnims     *anims,
	gint            base,
	const gboolean *flips
){
	guint i;

	standard_views(anims, base);
	for (i = 0; i < LF_MOBILE_BILLBOARD_ORIENTATIONS; i++)
		anims->views[i].flip = flips[i];
}

/*
 * state_anims:
 * The eight views and speed of @state for this enemy, or FALSE when it
 * has no such animation (DFU returns null).
 */
static gboolean
state_anims(
	LfMobileBillboard *self,
	LfMobileState      state,
	StateAnims        *anims
){
	static const gboolean ghost_flips[LF_MOBILE_BILLBOARD_ORIENTATIONS] = {
		FALSE, FALSE, TRUE, FALSE, FALSE, TRUE, FALSE, TRUE
	};
	static const gboolean rat_idle_flips[LF_MOBILE_BILLBOARD_ORIENTATIONS] = {
		FALSE, TRUE, TRUE, TRUE, FALSE, FALSE, FALSE, FALSE
	};
	static const gint thief_idle_records[LF_MOBILE_BILLBOARD_ORIENTATIONS] = {
		15, 11, 17, 18, 19, 18, 17, 11
	};
	const LfMobileEnemy *def;
	gboolean ghost;
	gboolean seducer;
	guint i;

	def = self->definition;
	ghost = def->id == MOBILE_GHOST || def->id == MOBILE_WRAITH;
	seducer = def->id == MOBILE_DAEDRA_SEDUCER && self->transformed;
	memset(anims, 0, sizeof(*anims));

	switch (state) {
	case LF_MOBILE_STATE_MOVE:
		anims->fps = MOVE_FPS;
		if (ghost)
			flipped_views(anims, 0, ghost_flips);
		else if (seducer)
			single_view(anims, 21);
		else
			standard_views(anims, 0);
		anims->bounce = def->id == MOBILE_SLAUGHTERFISH;
		break;
	case LF_MOBILE_STATE_PRIMARY_ATTACK:
		anims->fps = PRIMARY_ATTACK_FPS;
		if (ghost)
			flipped_views(anims, 5, ghost_flips);
		else if (seducer)
			single_view(anims, 20);
		else
			standard_views(anims, 5);
		break;
	case LF_MOBILE_STATE_HURT:
		anims->fps = HURT_FPS;
		if (seducer) {
			single_view(anims, 21);
			anims->fps = MOVE_FPS;
		} else {
			standard_views(anims, 10);
		}
		break;
	case LF_MOBILE_STATE_IDLE:
		anims->fps = IDLE_FPS;
		if (ghost) {
			flipped_views(anims, 0, ghost_flips);
			anims->fps = MOVE_FPS;
		} else if (seducer) {
			single_view(anims, 21);
			anims->fps = MOVE_FPS;
		} else if (def->female_texture == FEMALE_THIEF_TEXTURE &&
		           self->gender == LF_MOBILE_GENDER_FEMALE) {
			standard_views(anims, 15);
			for (i = 0; i < LF_MOBILE_BILLBOARD_ORIENTATIONS; i++)
				anims->views[i].record = thief_idle_records[i];
		} else if (def->id == MOBILE_RAT) {
			flipped_views(anims, 15, rat_idle_flips);
		} else if (def->id == MOBILE_SLAUGHTERFISH) {
			standard_views(anims, 0);
			anims->bounce = TRUE;
			anims->fps = MOVE_FPS;
		} else if (!def->has_idle) {
			standard_views(anims, 0);
			anims->fps = MOVE_FPS;
		} else {
			standard_views(anims, 15);
		}
		break;
	case LF_MOBILE_STATE_RANGED_ATTACK1:
		if (!def->has_ranged_attack1)
			return FALSE;
		standard_views(anims, 20);
		anims->fps = RANGED_FPS;
		break;
	case LF_MOBILE_STATE_RANGED_ATTACK2:
		if (!def->has_ranged_attack2)
			return FALSE;
		standard_views(anims, 25);
		anims->fps = RANGED_FPS;
		break;
	case LF_MOBILE_STATE_SPELL:
		if (seducer) {
			single_view(anims, 20);
			anims->fps = MOVE_FPS;
		} else {
			standard_views(anims, def->has_spell_animation ? 20 : 5);
			anims->fps = def->has_spell_animation ? RANGED_FPS : PRIMARY_ATTACK_FPS;
		}
		break;
	case LF_MOBILE_STATE_SEDUCER_TRANSFORM1:
		if (!def->has_seducer_transform1)
			return FALSE;
		single_view(anims, 23);
		anims->fps = MOVE_FPS;
		break;
	case LF_MOBILE_STATE_SEDUCER_TRANSFORM2:
		if (!def->has_seducer_transform2)
			return FALSE;
		single_view(anims, 22);
		anims->fps = MOVE_FPS;
		break;
	default:
		return FALSE;
	}

	/* flying enemies move (and idle) faster */
	if ((state == LF_MOBILE_STATE_MOVE || state == LF_MOBILE_STATE_IDLE) &&
	    def->behaviour == LF_MOBILE_BEHAVIOUR_FLYING)
		anims->fps = FLY_FPS;
	return TRUE;
}

/* frames of @record; the default while the archive is unknown */
static guint
record_frames(
	LfMobileBillboard *self,
	gint               record
){
	guint frames;

	if (record < 0 || (guint)record >= self->frame_counts->len)
		return LF_MOBILE_BILLBOARD_DEFAULT_FRAMES;
	frames = g_array_index(self->frame_counts, guint, record);
	return frames > 0 ? frames : 1;
}

/* whether @state runs a frame list with a hit frame */
static gboolean
is_attack_state(LfMobileState state)
{
	return state == LF_MOBILE_STATE_PRIMARY_ATTACK || state == LF_MOBILE_STATE_RANGED_ATTACK1 ||
	       state == LF_MOBILE_STATE_RANGED_ATTACK2;
}

/* DFU MobileUnit.IsPlayingOneShot */
static gboolean
is_one_shot(LfMobileState state)
{
	switch (state) {
	case LF_MOBILE_STATE_HURT:
	case LF_MOBILE_STATE_PRIMARY_ATTACK:
	case LF_MOBILE_STATE_RANGED_ATTACK1:
	case LF_MOBILE_STATE_RANGED_ATTACK2:
	case LF_MOBILE_STATE_SPELL:
	case LF_MOBILE_STATE_SEDUCER_TRANSFORM1:
	case LF_MOBILE_STATE_SEDUCER_TRANSFORM2:
		return TRUE;
	case LF_MOBILE_STATE_MOVE:
	case LF_MOBILE_STATE_IDLE:
	default:
		return FALSE;
	}
}

/*
 * apply_state:
 * DFU ApplyEnemyStateChange + ApplyEnemyState: the new state's views,
 * its frame list, and the first frame.  A frame list starting with the
 * hit frame fires at once (one of the frost daedra's sequences).
 */
static void
apply_state(
	LfMobileBillboard *self,
	LfMobileState      state,
	const StateAnims  *anims,
	guint              attack_variant,
	gboolean           reset_frame
){
	const LfMobileEnemy *def;
	gboolean fire;

	def = self->definition;
	self->state = state;
	self->anims = *anims;
	self->sequence = NULL;
	self->n_sequence = 0;
	self->timer = 0.0f;
	if (reset_frame) {
		self->frame = 0;
		self->reversed = FALSE;
	}

	switch (state) {
	case LF_MOBILE_STATE_PRIMARY_ATTACK:
		self->sequence = &def->attack_frames[attack_variant * LF_MOBILE_ENEMY_MAX_FRAMES];
		self->n_sequence = def->n_attack_frames[attack_variant];
		break;
	case LF_MOBILE_STATE_RANGED_ATTACK1:
	case LF_MOBILE_STATE_RANGED_ATTACK2:
		self->sequence = def->ranged_attack_frames;
		self->n_sequence = def->n_ranged_attack_frames;
		break;
	case LF_MOBILE_STATE_SPELL:
		self->sequence = def->spell_frames;
		self->n_sequence = def->n_spell_frames;
		break;
	case LF_MOBILE_STATE_SEDUCER_TRANSFORM1:
		self->sequence = def->seducer_transform1_frames;
		self->n_sequence = def->n_seducer_transform1_frames;
		break;
	case LF_MOBILE_STATE_SEDUCER_TRANSFORM2:
		self->sequence = def->seducer_transform2_frames;
		self->n_sequence = def->n_seducer_transform2_frames;
		break;
	case LF_MOBILE_STATE_MOVE:
	case LF_MOBILE_STATE_HURT:
	case LF_MOBILE_STATE_IDLE:
	default:
		break;
	}
	if (self->n_sequence == 0) {
		self->sequence = NULL;
		return;
	}

	/* start on the list's first frame, the iterator on the second */
	self->frame = self->sequence[0];
	self->iterator = 1;
	fire = FALSE;
	if (self->frame == LF_MOBILE_ENEMY_HIT_FRAME) {
		fire = is_attack_state(state);
		self->frame = self->iterator < self->n_sequence ? self->sequence[self->iterator++] : 0;
	}
	if (self->frame < 0)
		self->frame = 0;
	if (fire)
		g_signal_emit(self, signals[SIGNAL_ATTACK_FRAME], 0, state);
}

/* a state change from inside the animation (DFU ChangeEnemyState) */
static void
change_state(
	LfMobileBillboard *self,
	LfMobileState      state
){
	StateAnims anims;
	gboolean reset;

	if (state == self->state)
		return;
	if (!state_anims(self, state, &anims)) {
		/* DFU: no animation for the state defaults to idle */
		state = LF_MOBILE_STATE_IDLE;
		state_anims(self, state, &anims);
	}
	/* move and idle share frames for enemies without an idle group */
	reset = self->definition->has_idle ||
	        !((self->state == LF_MOBILE_STATE_IDLE && state == LF_MOBILE_STATE_MOVE) ||
	          (self->state == LF_MOBILE_STATE_MOVE && state == LF_MOBILE_STATE_IDLE));
	apply_state(self, state, &anims, 0, reset);
}

/* DFU NextStateAfterCurrentOneShot */
static LfMobileState
next_after_one_shot(LfMobileBillboard *self)
{
	if (self->state == LF_MOBILE_STATE_SEDUCER_TRANSFORM1)
		return LF_MOBILE_STATE_SEDUCER_TRANSFORM2;
	if (self->state == LF_MOBILE_STATE_SEDUCER_TRANSFORM2)
		self->transformed = TRUE;
	return LF_MOBILE_STATE_IDLE;
}

/* a one-shot ended: the next state, then animation-done */
static void
finish_one_shot(LfMobileBillboard *self)
{
	LfMobileState done;

	done = self->state;
	change_state(self, next_after_one_shot(self));
	g_signal_emit(self, signals[SIGNAL_ANIMATION_DONE], 0, done);
}

/*
 * step_frame:
 * One tick of DFU AnimateEnemy: attack lists advance their iterator
 * (the hit frame fires attack-frame and is skipped), everything else
 * steps the frame; the end of the record either ends a one-shot or
 * loops (bouncing loops reverse).
 */
static void
step_frame(LfMobileBillboard *self)
{
	guint frames;
	gboolean attack;

	attack = is_attack_state(self->state) && self->sequence != NULL;

	/* the frame list ran out: back to idle */
	if (attack && self->iterator >= self->n_sequence) {
		finish_one_shot(self);
		return;
	}

	if (!attack) {
		self->frame += self->reversed ? -1 : 1;
	} else {
		self->frame = self->sequence[self->iterator++];
		if (self->frame == LF_MOBILE_ENEMY_HIT_FRAME) {
			LfMobileState state;

			state = self->state;
			self->frame = self->iterator < self->n_sequence ?
			              self->sequence[self->iterator++] : self->frame;
			if (self->frame < 0)
				self->frame = 0;
			g_signal_emit(self, signals[SIGNAL_ATTACK_FRAME], 0, state);
			/* a handler may have changed the state (death) */
			if (self->state != state || self->corpse)
				return;
		}
		/* attack lists name valid frames; while the archive is
		 * unknown they are not checked against a frame count */
		if (self->frame_counts->len == 0)
			return;
	}

	frames = record_frames(self, self->anims.views[0].record);
	if (self->frame >= (gint)frames || (self->reversed && self->frame <= 0)) {
		if (is_one_shot(self->state)) {
			finish_one_shot(self);
		} else if (self->anims.bounce && !self->reversed) {
			self->frame = MAX((gint)frames - 2, 0);
			self->reversed = TRUE;
		} else {
			self->frame = 0;
			self->reversed = FALSE;
		}
	}
}

/* ------------------------------------------------------------------ */
/* Public                                                               */

LfMobileBillboard *
lf_mobile_billboard_new(
	const LfMobileEnemy *definition,
	LfMobileGender       gender
){
	LfMobileBillboard *self;
	StateAnims anims;
	LfMobileState state;

	g_return_val_if_fail(definition != NULL, NULL);

	self = (LfMobileBillboard *)g_object_new(LF_TYPE_MOBILE_BILLBOARD, NULL);
	self->scale = 1.0f;
	self->definition = lf_mobile_enemy_copy(definition);
	self->gender = gender;
	state = definition->has_idle ? LF_MOBILE_STATE_IDLE : LF_MOBILE_STATE_MOVE;
	state_anims(self, state, &anims);
	apply_state(self, state, &anims, 0, TRUE);
	return self;
}

gint
lf_mobile_billboard_get_archive(LfMobileBillboard *self)
{
	g_return_val_if_fail(LF_IS_MOBILE_BILLBOARD(self), 0);

	if (self->gender == LF_MOBILE_GENDER_FEMALE && self->definition->female_texture > 0)
		return self->definition->female_texture;
	return self->definition->male_texture;
}

void
lf_mobile_billboard_set_records(
	LfMobileBillboard *self,
	const guint       *frame_counts,
	const gfloat      *sizes,
	guint              n_records
){
	g_return_if_fail(LF_IS_MOBILE_BILLBOARD(self));
	g_return_if_fail(frame_counts != NULL || n_records == 0);

	g_array_set_size(self->frame_counts, 0);
	g_array_set_size(self->sizes, 0);
	g_array_append_vals(self->frame_counts, frame_counts, n_records);
	if (sizes != NULL)
		g_array_append_vals(self->sizes, sizes, n_records * 2);

	/* a frame beyond the new counts restarts the loop */
	if (self->sequence == NULL && self->frame >= (gint)record_frames(self, self->anims.views[0].record))
		self->frame = 0;
}

/*
 * lf_mobile_billboard_load_records:
 * Every record's frame count and world size from the sprite archive;
 * the corpse texture's size too when it can be read.
 */
gboolean
lf_mobile_billboard_load_records(
	LfMobileBillboard  *self,
	LfAssets           *assets,
	GError            **error
){
	g_autoptr(GArray) frames = NULL;
	g_autoptr(GArray) sizes = NULL;
	LfTextureFile *file;
	guint archive;
	guint count;
	guint i;
	gint corpse_archive;
	gint corpse_record;
	gfloat width;
	gfloat height;

	g_return_val_if_fail(LF_IS_MOBILE_BILLBOARD(self), FALSE);
	g_return_val_if_fail(LF_IS_ASSETS(assets), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* --- the sprite archive --- */
	archive = (guint)lf_mobile_billboard_get_archive(self);
	if (lf_assets_is_custom_archive(assets, archive)) {
		/*
		 * a mod's archive (DaggerfallMobileUnit.AssignMeshAndMaterial for
		 * a texture without a TEXTURE file): records while frame 0
		 * exists, each with its consecutive frames, sized by its first
		 * image and the record's XML scale, without the classic growth
		 */
		count = lf_assets_get_custom_record_count(assets, archive);
		if (count == 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
			            "sprite archive %u: no pack or mod provides Textures/%u_0-0.png",
			            archive, archive);
			return FALSE;
		}
		frames = g_array_sized_new(FALSE, TRUE, sizeof(guint), count);
		sizes = g_array_sized_new(FALSE, TRUE, sizeof(gfloat), count * 2);
		for (i = 0; i < count; i++) {
			guint n;
			guint w;
			guint h;
			gfloat sx;
			gfloat sy;

			n = lf_assets_get_flat_frame_count(assets, archive, i);
			if (!lf_assets_get_texture_size(assets, archive, i, &w, &h, error))
				return FALSE;
			lf_dfu_get_billboard_scale(lf_assets_get_vfs(assets), archive, i, &sx, &sy);
			width = (gfloat)w * sx * LF_WORLD_SCALE;
			height = (gfloat)h * sy * LF_WORLD_SCALE;
			g_array_append_val(frames, n);
			g_array_append_val(sizes, width);
			g_array_append_val(sizes, height);
		}
	} else {
		/* DaggerfallMobileUnit.CacheRecordSizesAndFrames: the TEXTURE
		 * file's records and frame counts, a pack replacing the images */
		file = lf_assets_get_texture_file(assets, archive, error);
		if (file == NULL)
			return FALSE;
		count = lf_texture_file_get_record_count(file);
		frames = g_array_sized_new(FALSE, TRUE, sizeof(guint), count);
		sizes = g_array_sized_new(FALSE, TRUE, sizeof(gfloat), count * 2);
		for (i = 0; i < count; i++) {
			guint n;

			n = lf_texture_file_get_frame_count(file, i);
			if (!lf_assets_get_billboard_size(assets, archive, i, &width, &height, error))
				return FALSE;
			g_array_append_val(frames, n);
			g_array_append_val(sizes, width);
			g_array_append_val(sizes, height);
		}
	}
	lf_mobile_billboard_set_records(self, (const guint *)(gpointer)frames->data,
	                                (const gfloat *)(gpointer)sizes->data, count);

	/* --- the corpse (optional: a missing corpse keeps the default) --- */
	corpse_archive = self->definition->corpse_texture_archive;
	corpse_record = self->definition->corpse_texture_record;
	if (self->gender == LF_MOBILE_GENDER_FEMALE && self->definition->female_corpse_texture_archive > 0) {
		corpse_archive = self->definition->female_corpse_texture_archive;
		corpse_record = self->definition->female_corpse_texture_record;
	}
	if (corpse_archive > 0 &&
	    lf_assets_get_billboard_size(assets, (guint)corpse_archive, (guint)corpse_record,
	                                 &width, &height, NULL)) {
		self->corpse_size[0] = width;
		self->corpse_size[1] = height;
	}
	return TRUE;
}

guint
lf_mobile_billboard_get_record_count(LfMobileBillboard *self)
{
	g_return_val_if_fail(LF_IS_MOBILE_BILLBOARD(self), 0);

	return self->frame_counts->len;
}

void
lf_mobile_billboard_get_size(
	LfMobileBillboard *self,
	gfloat            *out_width,
	gfloat            *out_height
){
	gfloat width;
	gfloat height;

	g_return_if_fail(LF_IS_MOBILE_BILLBOARD(self));

	if (self->corpse) {
		width = self->corpse_size[0];
		height = self->corpse_size[1];
	} else if (self->sizes->len >= 2) {
		width = g_array_index(self->sizes, gfloat, 0);
		height = g_array_index(self->sizes, gfloat, 1);
	} else {
		width = LF_MOBILE_BILLBOARD_DEFAULT_WIDTH;
		height = LF_MOBILE_BILLBOARD_DEFAULT_HEIGHT;
	}
	/* M11: a special foe stands (and lies) larger */
	width *= self->scale;
	height *= self->scale;
	if (out_width != NULL)
		*out_width = width;
	if (out_height != NULL)
		*out_height = height;
}

gint
lf_mobile_billboard_get_current_frame(LfMobileBillboard *self)
{
	g_return_val_if_fail(LF_IS_MOBILE_BILLBOARD(self), 0);

	return self->frame;
}

LfMobileState
lf_mobile_billboard_get_state(LfMobileBillboard *self)
{
	g_return_val_if_fail(LF_IS_MOBILE_BILLBOARD(self), LF_MOBILE_STATE_IDLE);

	return self->state;
}

gboolean
lf_mobile_billboard_is_corpse(LfMobileBillboard *self)
{
	g_return_val_if_fail(LF_IS_MOBILE_BILLBOARD(self), FALSE);

	return self->corpse;
}

/*
 * lf_mobile_billboard_set_state:
 * Plays @state from its first frame, even when it is already playing
 * (a second attack restarts the swing).  Unknown animations and empty
 * attack variants are refused.
 */
gboolean
lf_mobile_billboard_set_state(
	LfMobileBillboard *self,
	LfMobileState      state,
	guint              attack_variant
){
	StateAnims anims;

	g_return_val_if_fail(LF_IS_MOBILE_BILLBOARD(self), FALSE);

	if (self->corpse)
		return FALSE;
	if (state == LF_MOBILE_STATE_PRIMARY_ATTACK &&
	    (attack_variant >= 5 || self->definition->n_attack_frames[attack_variant] == 0))
		return FALSE;
	if (!state_anims(self, state, &anims))
		return FALSE;
	apply_state(self, state, &anims, state == LF_MOBILE_STATE_PRIMARY_ATTACK ? attack_variant : 0,
	            TRUE);
	return TRUE;
}

gboolean
lf_mobile_billboard_is_playing_one_shot(LfMobileBillboard *self)
{
	g_return_val_if_fail(LF_IS_MOBILE_BILLBOARD(self), FALSE);

	return !self->corpse && is_one_shot(self->state);
}

/*
 * lf_mobile_billboard_update:
 * Looping states follow @moving (DFU EnemyMotor.UpdateToIdleOrMoveAnim);
 * then whole frames run at the state's speed.  A corpse never animates.
 */
void
lf_mobile_billboard_update(
	LfMobileBillboard *self,
	gfloat             delta,
	gboolean           moving
){
	g_autoptr(LfMobileBillboard) hold = NULL;
	gfloat step;
	guint guard;

	g_return_if_fail(LF_IS_MOBILE_BILLBOARD(self));

	/* M11 (U11.5): the hit flash fades whatever the state */
	if (isfinite(delta) && delta > 0.0f)
		self->flash_left = MAX(self->flash_left - delta, 0.0f);
	if (self->corpse || !isfinite(delta) || delta <= 0.0f)
		return;
	hold = (LfMobileBillboard *)g_object_ref(self);

	if (!is_one_shot(self->state))
		change_state(self, moving ? LF_MOBILE_STATE_MOVE : LF_MOBILE_STATE_IDLE);

	/* at most a second of frames per update keeps a stall bounded */
	self->timer += MIN(delta, 1.0f);
	for (guard = 0; guard < 64 && !self->corpse; guard++) {
		step = 1.0f / MAX(self->anims.fps, 1.0f);
		if (self->timer < step)
			break;
		self->timer -= step;
		step_frame(self);
	}
}

/*
 * lf_mobile_billboard_get_frame:
 * DFU UpdateOrientation: the signed angle between the enemy's heading
 * and the direction to the viewer picks one of eight views (0 front,
 * 4 back, 1-3 the viewer's left side, 5-7 the right side, mirrored).
 * The giant scorpion's sprites face the other way.  The frame is the
 * animation's, wrapped into the chosen record's frames.
 */
void
lf_mobile_billboard_get_frame(
	LfMobileBillboard *self,
	const gfloat      *entity_position,
	gfloat             entity_yaw,
	const gfloat      *viewer_position,
	gint              *out_record,
	gint              *out_frame,
	gboolean          *out_flip
){
	gfloat forward_x;
	gfloat forward_z;
	gfloat dx;
	gfloat dz;
	gfloat along;
	gfloat right;
	gfloat angle;
	gint orientation;
	gint record;
	gint frames;
	gboolean flip;

	g_return_if_fail(LF_IS_MOBILE_BILLBOARD(self));
	g_return_if_fail(entity_position != NULL);
	g_return_if_fail(viewer_position != NULL);
	g_return_if_fail(out_record != NULL && out_frame != NULL && out_flip != NULL);

	/* --- corpses are one still record --- */
	if (self->corpse) {
		if (self->gender == LF_MOBILE_GENDER_FEMALE &&
		    self->definition->female_corpse_texture_archive > 0)
			*out_record = self->definition->female_corpse_texture_record;
		else
			*out_record = self->definition->corpse_texture_record;
		*out_frame = 0;
		*out_flip = FALSE;
		return;
	}

	/* --- the view --- */
	lf_entity_yaw_forward(entity_yaw, &forward_x, &forward_z);
	dx = viewer_position[0] - entity_position[0];
	dz = viewer_position[2] - entity_position[2];
	along = dx * forward_x + dz * forward_z;
	/* the enemy's right in engine space is (-cos yaw, 0, sin yaw) */
	right = dx * -forward_z + dz * forward_x;
	angle = (dx == 0.0f && dz == 0.0f) ? 0.0f : atan2f(right, along) * 180.0f / (gfloat)G_PI;
	orientation = -(gint)lroundf(angle / (360.0f / (gfloat)LF_MOBILE_BILLBOARD_ORIENTATIONS));
	orientation = ((orientation % LF_MOBILE_BILLBOARD_ORIENTATIONS) + LF_MOBILE_BILLBOARD_ORIENTATIONS) %
	              LF_MOBILE_BILLBOARD_ORIENTATIONS;

	record = self->anims.views[orientation].record;
	flip = self->anims.views[orientation].flip;
	if (self->definition->id == MOBILE_GIANT_SCORPION)
		flip = !flip;

	/* --- the frame, wrapped into the record seen --- */
	frames = (gint)record_frames(self, record);
	*out_record = record;
	*out_frame = frames > 0 ? CLAMP(self->frame, 0, G_MAXINT) % frames : 0;
	*out_flip = flip;
}

void
lf_mobile_billboard_set_corpse(LfMobileBillboard *self)
{
	g_return_if_fail(LF_IS_MOBILE_BILLBOARD(self));

	self->corpse = TRUE;
	self->sequence = NULL;
	self->n_sequence = 0;
	self->frame = 0;
}

void
lf_mobile_billboard_set_corpse_texture(
	LfMobileBillboard *self,
	gint               archive,
	gint               record
){
	g_return_if_fail(LF_IS_MOBILE_BILLBOARD(self));

	self->definition->corpse_texture_archive = archive;
	self->definition->corpse_texture_record = record;
	self->definition->female_corpse_texture_archive = 0;
	self->definition->female_corpse_texture_record = 0;
}

void
lf_mobile_billboard_stand_up(LfMobileBillboard *self)
{
	g_return_if_fail(LF_IS_MOBILE_BILLBOARD(self));

	if (!self->corpse)
		return;
	self->corpse = FALSE;
	if (!lf_mobile_billboard_set_state(self, LF_MOBILE_STATE_IDLE, 0))
		lf_mobile_billboard_set_state(self, LF_MOBILE_STATE_MOVE, 0);
}

/*
 * lf_mobile_billboard_draw:
 * One upright, camera-facing quad (libregnum's billboard batch, as the
 * scene's flats) pivoted at the feet; the texture of the chosen record
 * and frame, mirrored through a negative UV width.
 */
void
lf_mobile_billboard_draw(
	LfMobileBillboard *self,
	LfAssets          *assets,
	const gfloat      *entity_position,
	gfloat             entity_yaw,
	const gfloat      *eye
){
	g_autoptr(GError) error = NULL;
	GrlTexture *texture;
	GrlVector3 position;
	GrlVector3 camera;
	GrlRectangle uv;
	GrlColor tint;
	GrlTexture *glow_map;
	gboolean glows;
	guint archive;
	gint record;
	gint frame;
	gboolean flip;
	gfloat width;
	gfloat height;

	g_return_if_fail(LF_IS_MOBILE_BILLBOARD(self));
	g_return_if_fail(LF_IS_ASSETS(assets));
	g_return_if_fail(entity_position != NULL && eye != NULL);

	lf_mobile_billboard_get_frame(self, entity_position, entity_yaw, eye, &record, &frame, &flip);
	archive = (guint)lf_mobile_billboard_get_archive(self);
	if (self->corpse)
		archive = (guint)((self->gender == LF_MOBILE_GENDER_FEMALE &&
		                   self->definition->female_corpse_texture_archive > 0) ?
		                  self->definition->female_corpse_texture_archive :
		                  self->definition->corpse_texture_archive);

	/* --- texture and size of the record (the cached record sizes of
	 * the sprite archive, which a mod's archive needs; corpses ask) --- */
	texture = lf_assets_get_texture(assets, archive, (guint)record, (guint)frame, TRUE, &error);
	if (texture != NULL && !self->corpse && record >= 0 &&
	    (guint)record * 2 + 1 < self->sizes->len) {
		width = g_array_index(self->sizes, gfloat, (guint)record * 2);
		height = g_array_index(self->sizes, gfloat, (guint)record * 2 + 1);
	} else if (texture == NULL ||
	    !lf_assets_get_billboard_size(assets, archive, (guint)record, &width, &height,
	                                  error == NULL ? &error : NULL)) {
		if (!self->warned)
			g_debug("mobile billboard: TEXTURE.%03u %d-%d unavailable: %s", archive, record,
			        frame, error != NULL ? error->message : "no size");
		self->warned = TRUE;
		return;
	}
	/* M11 (U11.2): a special foe's (or Meaner Monsters') size */
	width *= self->scale;
	height *= self->scale;
	/* G9 (combat.telegraphs): the wind-up is a pose, not only a tint: the
	 * foe draws itself up a tenth taller and a little narrower as the
	 * blow comes back */
	if (self->tell > 0.0f && !self->corpse) {
		height *= 1.0f + 0.1f * self->tell;
		width *= 1.0f - 0.04f * self->tell;
	}

	/* --- the quad --- */
	position.x = entity_position[0];
	position.y = entity_position[1];
	position.z = entity_position[2];
	if (self->batch == NULL) {
		self->batch = lrg_billboard_batch_new();
		lrg_billboard_batch_add(self->batch, 0, &position, width, height);
	}
	lrg_billboard_batch_set_position(self->batch, 0, &position);
	lrg_billboard_batch_set_size(self->batch, 0, width, height);
	lrg_billboard_batch_set_material_texture(self->batch, 0, texture);
	uv.x = flip ? 1.0f : 0.0f;
	uv.y = 0.0f;
	uv.width = flip ? -1.0f : 1.0f;
	uv.height = 1.0f;
	lrg_billboard_batch_set_uv(self->batch, 0, &uv);

	/*
	 * --- light (enemy AI lane): glowing enemies keep their own colour
	 * under any light, as emissive light flats do; spectral ones blend
	 * translucent with DFU's ghost cut-off; everything else (corpses
	 * too) is lit per quad like the scene's flats
	 */
	/*
	 * A pack's _Emission map (the will-o'-wisp, the hell hound): the
	 * sprite is lit like any other and the map glows on top of it
	 * (lf_assets_load_sprite_glow(), DFU's emission map on the lit
	 * material), so a definition's glow colour no longer makes the
	 * whole sprite unlit; its light aura stays (the lighting lane)
	 */
	glow_map = lf_assets_get_sprite_glow(assets, archive, (guint)record, (guint)frame);
	glows = glow_map == NULL && lf_mobile_billboard_get_glow(self, NULL, NULL);
	tint.r = 255;
	tint.g = 255;
	tint.b = 255;
	tint.a = 255;
	/* M11 (U11.2): an elite or a champion keeps its glow under any light */
	if (self->highlighted && !self->corpse) {
		glows = TRUE;
		tint.r = (guint8)CLAMP(self->highlight[0] * 255.0f, 0.0f, 255.0f);
		tint.g = (guint8)CLAMP(self->highlight[1] * 255.0f, 0.0f, 255.0f);
		tint.b = (guint8)CLAMP(self->highlight[2] * 255.0f, 0.0f, 255.0f);
	}
	/* M11 (U11.5): a struck foe flashes in the flash colour, unlit */
	if (self->flash_left > 0.0f && !self->corpse) {
		glows = TRUE;
		tint.r = (guint8)CLAMP(self->flash[0] * 255.0f, 0.0f, 255.0f);
		tint.g = (guint8)CLAMP(self->flash[1] * 255.0f, 0.0f, 255.0f);
		tint.b = (guint8)CLAMP(self->flash[2] * 255.0f, 0.0f, 255.0f);
	}
	lrg_billboard_batch_set_emissive(self->batch, 0, glows);
	if (lf_mobile_billboard_is_spectral(self)) {
		tint.a = LF_MOBILE_BILLBOARD_SPECTRAL_ALPHA;
		lrg_billboard_batch_set_alpha_cutoff(self->batch, 0.1f);
	} else {
		lrg_billboard_batch_set_alpha_cutoff(self->batch, LRG_BILLBOARD_BATCH_DEFAULT_CUTOFF);
	}
	/* M12 (U12.2): a wind-up glows towards a hot orange, unlit */
	if (self->tell > 0.0f && !self->corpse) {
		tint.r = (guint8)((gfloat)tint.r + (255.0f - (gfloat)tint.r) * self->tell);
		tint.g = (guint8)((gfloat)tint.g + (140.0f - (gfloat)tint.g) * self->tell);
		tint.b = (guint8)((gfloat)tint.b + (40.0f - (gfloat)tint.b) * self->tell);
		lrg_billboard_batch_set_emissive(self->batch, 0, TRUE);
	}
	lrg_billboard_batch_set_tint(self->batch, 0, &tint);

	camera.x = eye[0];
	camera.y = eye[1];
	camera.z = eye[2];

	/* --- G9: the wind-up's outline: the sprite again, four times, a
	 * thumb's width to every side, hot orange and unlit, under the foe --- */
	if (self->tell > 0.0f && !self->corpse) {
		static const gfloat steps[4][2] = { { 1.0f, 0.0f }, { -1.0f, 0.0f }, { 0.0f, 1.0f }, { 0.0f, -1.0f } };
		GrlColor rim;
		gfloat right[2];
		gfloat length;
		gfloat spread;
		guint q;

		/* the camera's right in the ground plane */
		right[0] = eye[2] - position.z;
		right[1] = -(eye[0] - position.x);
		length = sqrtf(right[0] * right[0] + right[1] * right[1]);
		if (length > 1e-4f) {
			right[0] /= length;
			right[1] /= length;
		} else {
			right[0] = 1.0f;
			right[1] = 0.0f;
		}
		spread = 0.03f + 0.03f * height;
		if (self->outline == NULL)
			self->outline = lrg_billboard_batch_new();
		lrg_billboard_batch_clear(self->outline);
		rim.r = 255;
		rim.g = 150;
		rim.b = 40;
		rim.a = (guint8)(255.0f * CLAMP(self->tell, 0.25f, 1.0f));
		for (q = 0; q < 4; q++) {
			GrlVector3 at;

			at.x = position.x + right[0] * steps[q][0] * spread;
			at.y = position.y + steps[q][1] * spread;
			at.z = position.z + right[1] * steps[q][0] * spread;
			lrg_billboard_batch_add(self->outline, 0, &at, width, height);
			lrg_billboard_batch_set_uv(self->outline, q, &uv);
			lrg_billboard_batch_set_emissive(self->outline, q, TRUE);
			lrg_billboard_batch_set_tint(self->outline, q, &rim);
		}
		lrg_billboard_batch_set_material_texture(self->outline, 0, texture);
		lrg_billboard_batch_set_alpha_cutoff(self->outline, LRG_BILLBOARD_BATCH_DEFAULT_CUTOFF);
		lrg_billboard_batch_draw(self->outline, &camera);
	} else if (self->outline != NULL) {
		g_clear_object(&self->outline);
	}
	/* gaps G8: receives the sun's shadows and casts next frame; a
	 * definition with NoShadow casts none (DFU ShadowCastingMode.Off) */
	if (lf_mobile_billboard_casts_shadow(self))
		lf_lighting_billboard_actor(self->batch);
	else
		lf_lighting_billboard_receiver(self->batch);
	lrg_billboard_batch_draw(self->batch, &camera);

	/* --- the glow layer: the same quad a centimetre nearer the eye,
	 * unlit, while no flash or wind-up already lights the whole sprite --- */
	if (glow_map != NULL && self->flash_left <= 0.0f && self->tell <= 0.0f) {
		GrlVector3 near;
		GrlColor white;
		gfloat to_eye[3];
		gfloat length;

		to_eye[0] = eye[0] - position.x;
		to_eye[1] = 0.0f;
		to_eye[2] = eye[2] - position.z;
		length = sqrtf(to_eye[0] * to_eye[0] + to_eye[2] * to_eye[2]);
		near = position;
		if (length > 1e-4f) {
			near.x += to_eye[0] / length * 0.01f;
			near.z += to_eye[2] / length * 0.01f;
		}
		if (self->glow == NULL) {
			self->glow = lrg_billboard_batch_new();
			lrg_billboard_batch_add(self->glow, 0, &near, width, height);
		}
		lrg_billboard_batch_set_position(self->glow, 0, &near);
		lrg_billboard_batch_set_size(self->glow, 0, width, height);
		lrg_billboard_batch_set_material_texture(self->glow, 0, glow_map);
		lrg_billboard_batch_set_uv(self->glow, 0, &uv);
		lrg_billboard_batch_set_emissive(self->glow, 0, TRUE);
		white.r = 255;
		white.g = 255;
		white.b = 255;
		white.a = tint.a;
		lrg_billboard_batch_set_tint(self->glow, 0, &white);
		lrg_billboard_batch_set_alpha_cutoff(self->glow, 0.02f);
		lrg_billboard_batch_draw(self->glow, &camera);
	}
}

gboolean
lf_mobile_billboard_casts_shadow(LfMobileBillboard *self)
{
	g_return_val_if_fail(LF_IS_MOBILE_BILLBOARD(self), TRUE);

	return self->definition == NULL || !self->definition->no_shadow;
}

/* the definition's glow colour (0xRRGGBBAA, alpha the scale) while alive */
gboolean
lf_mobile_billboard_get_glow(
	LfMobileBillboard *self,
	gfloat            *out_rgb,
	gfloat            *out_scale
){
	guint32 glow;

	g_return_val_if_fail(LF_IS_MOBILE_BILLBOARD(self), FALSE);

	glow = self->definition->glow_color;
	if (glow == 0 || self->corpse)
		return FALSE;
	if (out_rgb != NULL) {
		out_rgb[0] = (gfloat)((glow >> 24) & 0xffu) / 255.0f;
		out_rgb[1] = (gfloat)((glow >> 16) & 0xffu) / 255.0f;
		out_rgb[2] = (gfloat)((glow >> 8) & 0xffu) / 255.0f;
	}
	if (out_scale != NULL)
		*out_scale = (gfloat)(glow & 0xffu) / 255.0f;
	return TRUE;
}

gboolean
lf_mobile_billboard_is_spectral(LfMobileBillboard *self)
{
	g_return_val_if_fail(LF_IS_MOBILE_BILLBOARD(self), FALSE);

	return self->definition->behaviour == LF_MOBILE_BEHAVIOUR_SPECTRAL && !self->corpse;
}

/* the batch keeps a texture reference; drop it with the GPU */
void
lf_mobile_billboard_release_gpu(LfMobileBillboard *self)
{
	g_return_if_fail(LF_IS_MOBILE_BILLBOARD(self));

	g_clear_object(&self->batch);
	g_clear_object(&self->outline);
}

/* M11 (U11.2): the drawn size's factor, clamped to a sane range */
void
lf_mobile_billboard_set_scale(
	LfMobileBillboard *self,
	gfloat             scale
){
	g_return_if_fail(LF_IS_MOBILE_BILLBOARD(self));

	if (!isfinite(scale))
		scale = 1.0f;
	self->scale = CLAMP(scale, 0.1f, 10.0f);
}

gfloat
lf_mobile_billboard_get_scale(LfMobileBillboard *self)
{
	g_return_val_if_fail(LF_IS_MOBILE_BILLBOARD(self), 1.0f);

	return self->scale;
}

/* M11 (U11.2): a glow colour (NULL: none), kept while alive */
void
lf_mobile_billboard_set_highlight(
	LfMobileBillboard *self,
	const gfloat      *rgb
){
	guint i;

	g_return_if_fail(LF_IS_MOBILE_BILLBOARD(self));

	self->highlighted = rgb != NULL;
	for (i = 0; i < 3; i++)
		self->highlight[i] = rgb != NULL ? CLAMP(rgb[i], 0.0f, 1.0f) : 0.0f;
}

gboolean
lf_mobile_billboard_get_highlight(
	LfMobileBillboard *self,
	gfloat            *out_rgb
){
	guint i;

	g_return_val_if_fail(LF_IS_MOBILE_BILLBOARD(self), FALSE);

	if (out_rgb != NULL)
		for (i = 0; i < 3; i++)
			out_rgb[i] = self->highlight[i];
	return self->highlighted;
}

/* M11 (U11.5): the hit flash */
void
lf_mobile_billboard_flash(
	LfMobileBillboard *self,
	const gfloat      *rgb,
	gfloat             seconds
){
	guint i;

	g_return_if_fail(LF_IS_MOBILE_BILLBOARD(self));
	g_return_if_fail(rgb != NULL);

	self->flash_left = isfinite(seconds) && seconds > 0.0f ? MIN(seconds, 5.0f) : 0.0f;
	for (i = 0; i < 3; i++)
		self->flash[i] = CLAMP(rgb[i], 0.0f, 1.0f);
}

gfloat
lf_mobile_billboard_get_flash(
	LfMobileBillboard *self,
	gfloat            *out_rgb
){
	guint i;

	g_return_val_if_fail(LF_IS_MOBILE_BILLBOARD(self), 0.0f);

	if (out_rgb != NULL)
		for (i = 0; i < 3; i++)
			out_rgb[i] = self->flash[i];
	return self->flash_left;
}

/* M12 (U12.2): the wind-up's tell, clamped */
void
lf_mobile_billboard_set_tell(
	LfMobileBillboard *self,
	gfloat             strength
){
	g_return_if_fail(LF_IS_MOBILE_BILLBOARD(self));

	if (!isfinite(strength))
		strength = 0.0f;
	self->tell = CLAMP(strength, 0.0f, 1.0f);
}

gfloat
lf_mobile_billboard_get_tell(LfMobileBillboard *self)
{
	g_return_val_if_fail(LF_IS_MOBILE_BILLBOARD(self), 0.0f);

	return self->tell;
}
