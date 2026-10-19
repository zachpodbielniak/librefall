/*
 * lf-prey.c - hunts: a prey, its difficulty and the hunt's rules
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.3.  The shape follows the prey hunts of World of
 * Warcraft (a named target at a chosen difficulty, followed from signs,
 * harrying its hunter, striking first, paying in a hunt currency); the
 * numbers, words and rules are librefall's own.  See
 * docs/entity/hunts.org.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

G_DEFINE_ENUM_TYPE(LfHuntDifficulty, lf_hunt_difficulty,
	G_DEFINE_ENUM_VALUE(LF_HUNT_DIFFICULTY_NORMAL, "normal"),
	G_DEFINE_ENUM_VALUE(LF_HUNT_DIFFICULTY_HARD, "hard"),
	G_DEFINE_ENUM_VALUE(LF_HUNT_DIFFICULTY_NIGHTMARE, "nightmare"))

G_DEFINE_ENUM_TYPE(LfHuntSignKind, lf_hunt_sign_kind,
	G_DEFINE_ENUM_VALUE(LF_HUNT_SIGN_TRACKS, "tracks"),
	G_DEFINE_ENUM_VALUE(LF_HUNT_SIGN_BLOOD, "blood"),
	G_DEFINE_ENUM_VALUE(LF_HUNT_SIGN_REMAINS, "remains"),
	G_DEFINE_ENUM_VALUE(LF_HUNT_SIGN_RUMOUR, "rumour"))

G_DEFINE_ENUM_TYPE(LfHuntTorment, lf_hunt_torment,
	G_DEFINE_ENUM_VALUE(LF_HUNT_TORMENT_MINIONS, "minions"),
	G_DEFINE_ENUM_VALUE(LF_HUNT_TORMENT_HOBBLE, "hobble"),
	G_DEFINE_ENUM_VALUE(LF_HUNT_TORMENT_UNNERVE, "unnerve"),
	G_DEFINE_ENUM_VALUE(LF_HUNT_TORMENT_THEFT, "theft"))

G_DEFINE_ENUM_TYPE(LfHuntArmorSlot, lf_hunt_armor_slot,
	G_DEFINE_ENUM_VALUE(LF_HUNT_ARMOR_ANY, "any"),
	G_DEFINE_ENUM_VALUE(LF_HUNT_ARMOR_CUIRASS, "cuirass"),
	G_DEFINE_ENUM_VALUE(LF_HUNT_ARMOR_GAUNTLETS, "gauntlets"),
	G_DEFINE_ENUM_VALUE(LF_HUNT_ARMOR_GREAVES, "greaves"),
	G_DEFINE_ENUM_VALUE(LF_HUNT_ARMOR_PAULDRON, "pauldron"),
	G_DEFINE_ENUM_VALUE(LF_HUNT_ARMOR_HELM, "helm"),
	G_DEFINE_ENUM_VALUE(LF_HUNT_ARMOR_BOOTS, "boots"),
	G_DEFINE_ENUM_VALUE(LF_HUNT_ARMOR_SHIELD, "shield"))

G_DEFINE_ENUM_TYPE(LfHuntOutcome, lf_hunt_outcome,
	G_DEFINE_ENUM_VALUE(LF_HUNT_OUTCOME_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_HUNT_OUTCOME_SLAIN, "slain"),
	G_DEFINE_ENUM_VALUE(LF_HUNT_OUTCOME_SPARED, "spared"),
	G_DEFINE_ENUM_VALUE(LF_HUNT_OUTCOME_ABANDONED, "abandoned"),
	G_DEFINE_ENUM_VALUE(LF_HUNT_OUTCOME_FAILED, "failed"))

/* the longest name a record keeps */
#define TEXT_MAX (96)

struct _LfPrey {
	gint              ref_count;
	guint32           seed;
	gchar            *name;
	gchar            *kind_name;
	gint              mobile_id;
	gboolean          humanoid;
	gint              level;
	LfFoeRank         rank;
	guint             affixes;
	LfHuntDifficulty  difficulty;
	guint             revenant_id;
};

G_DEFINE_BOXED_TYPE(LfPrey, lf_prey, lf_prey_ref, lf_prey_unref)

/* =========================================================================
 * Mixing
 * ========================================================================= */

guint32
lf_hunt_hash(
	guint32 seed,
	guint32 a,
	guint32 b
){
	guint32 values[3];
	guint32 hash;
	guint i;
	guint k;

	/* FNV-1a over the twelve bytes, then murmur's final avalanche so
	 * neighbouring indices land far apart */
	values[0] = seed;
	values[1] = a;
	values[2] = b;
	hash = 2166136261u;
	for (i = 0; i < 3; i++) {
		for (k = 0; k < 4; k++) {
			hash ^= (values[i] >> (k * 8)) & 0xffu;
			hash *= 16777619u;
		}
	}
	hash ^= hash >> 16;
	hash *= 0x85ebca6bu;
	hash ^= hash >> 13;
	hash *= 0xc2b2ae35u;
	hash ^= hash >> 16;
	return hash;
}

/* a draw of 0 .. 1 from the hash */
static gdouble
unit_of(guint32 hash)
{
	return (gdouble)hash / 4294967296.0;
}

/* the salts of the rules' draws */
enum {
	SALT_AFFIX = 1,
	SALT_LAIR_BEARING,
	SALT_LAIR_DISTANCE,
	SALT_SIGN_ASIDE,
	SALT_SIGN_KIND,
	SALT_TORMENT_TIME,
	SALT_TORMENT_KIND,
	SALT_AMBUSH,
	SALT_TEXT
};

/* =========================================================================
 * The record
 * ========================================================================= */

static gchar *
clip(const gchar *text)
{
	if (text == NULL)
		return g_strdup("");
	if (g_utf8_strlen(text, -1) > TEXT_MAX)
		return g_utf8_substring(text, 0, TEXT_MAX);
	return g_strdup(text);
}

LfPrey *
lf_prey_new(
	guint32           seed,
	gint              mobile_id,
	const gchar      *kind_name,
	gboolean          humanoid,
	gint              player_level,
	LfHuntDifficulty  difficulty
){
	g_autoptr(LfRandom) random = NULL;
	LfPrey *self;
	guint count;

	self = g_new0(LfPrey, 1);
	self->ref_count = 1;
	self->seed = seed;
	self->mobile_id = mobile_id;
	self->kind_name = clip(kind_name);
	self->humanoid = humanoid;
	self->difficulty = CLAMP(difficulty, LF_HUNT_DIFFICULTY_NORMAL, LF_HUNT_DIFFICULTY_NIGHTMARE);
	self->level = lf_hunt_prey_level(player_level, self->difficulty);
	self->rank = lf_hunt_prey_rank(self->difficulty);

	/* --- a champion's powers: drawn once from its seed --- */
	count = lf_hunt_prey_affix_count(self->level, self->difficulty);
	if (count > 0) {
		random = lf_random_new((guint64)lf_hunt_hash(seed, SALT_AFFIX, (guint32)self->difficulty));
		self->affixes = lf_foe_roll_affixes(count, random);
	}
	self->name = lf_foe_make_name(self->rank, self->affixes, humanoid, seed);
	return self;
}

LfPrey *
lf_prey_new_revenant(
	guint             revenant_id,
	guint32           seed,
	const gchar      *name,
	gint              mobile_id,
	const gchar      *kind_name,
	gboolean          humanoid,
	gint              level,
	LfFoeRank         rank,
	LfHuntDifficulty  difficulty
){
	LfPrey *self;

	self = g_new0(LfPrey, 1);
	self->ref_count = 1;
	self->seed = seed;
	self->name = clip(name);
	self->kind_name = clip(kind_name);
	self->mobile_id = mobile_id;
	self->humanoid = humanoid;
	self->level = CLAMP(level, 1, 100);
	self->rank = rank;
	self->difficulty = CLAMP(difficulty, LF_HUNT_DIFFICULTY_NORMAL, LF_HUNT_DIFFICULTY_NIGHTMARE);
	self->revenant_id = revenant_id;
	return self;
}

LfPrey *
lf_prey_ref(LfPrey *self)
{
	g_return_val_if_fail(self != NULL, NULL);

	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_prey_unref(LfPrey *self)
{
	if (self == NULL || !g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->name);
	g_free(self->kind_name);
	g_free(self);
}

guint32
lf_prey_get_seed(const LfPrey *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->seed;
}

const gchar *
lf_prey_get_name(const LfPrey *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->name;
}

const gchar *
lf_prey_get_kind_name(const LfPrey *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->kind_name;
}

gint
lf_prey_get_mobile_id(const LfPrey *self)
{
	g_return_val_if_fail(self != NULL, -1);
	return self->mobile_id;
}

gboolean
lf_prey_is_humanoid(const LfPrey *self)
{
	g_return_val_if_fail(self != NULL, FALSE);
	return self->humanoid;
}

gint
lf_prey_get_level(const LfPrey *self)
{
	g_return_val_if_fail(self != NULL, 1);
	return self->level;
}

LfFoeRank
lf_prey_get_rank(const LfPrey *self)
{
	g_return_val_if_fail(self != NULL, LF_FOE_RANK_PLAIN);
	return self->rank;
}

guint
lf_prey_get_affixes(const LfPrey *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->affixes;
}

LfHuntDifficulty
lf_prey_get_difficulty(const LfPrey *self)
{
	g_return_val_if_fail(self != NULL, LF_HUNT_DIFFICULTY_NORMAL);
	return self->difficulty;
}

guint
lf_prey_get_revenant_id(const LfPrey *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->revenant_id;
}

GVariant *
lf_prey_save_state(const LfPrey *self)
{
	GVariantBuilder builder;
	g_autofree gchar *affixes = NULL;

	g_return_val_if_fail(self != NULL, NULL);

	affixes = lf_foe_affixes_to_string(self->affixes);
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "seed", g_variant_new_uint32(self->seed));
	g_variant_builder_add(&builder, "{sv}", "name", g_variant_new_string(self->name));
	g_variant_builder_add(&builder, "{sv}", "kind-name", g_variant_new_string(self->kind_name));
	g_variant_builder_add(&builder, "{sv}", "mobile-id", g_variant_new_int32(self->mobile_id));
	g_variant_builder_add(&builder, "{sv}", "humanoid", g_variant_new_boolean(self->humanoid));
	g_variant_builder_add(&builder, "{sv}", "level", g_variant_new_int32(self->level));
	g_variant_builder_add(&builder, "{sv}", "rank",
	                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_FOE_RANK, (gint)self->rank)));
	g_variant_builder_add(&builder, "{sv}", "affixes", g_variant_new_string(affixes));
	g_variant_builder_add(&builder, "{sv}", "difficulty",
	                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_HUNT_DIFFICULTY, (gint)self->difficulty)));
	g_variant_builder_add(&builder, "{sv}", "revenant", g_variant_new_uint32(self->revenant_id));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* a field of @state of @type, or an error */
static GVariant *
require_field(
	GVariant            *state,
	const gchar         *key,
	const GVariantType  *type,
	GError             **error
){
	GVariant *value;

	value = g_variant_lookup_value(state, key, type);
	if (value == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "prey: missing or bad \"%s\"", key);
	return value;
}

LfPrey *
lf_prey_new_from_state(
	GVariant  *state,
	GError   **error
){
	g_autoptr(GVariant) seed = NULL;
	g_autoptr(GVariant) name = NULL;
	g_autoptr(GVariant) kind_name = NULL;
	g_autoptr(GVariant) mobile_id = NULL;
	g_autoptr(GVariant) humanoid = NULL;
	g_autoptr(GVariant) level = NULL;
	g_autoptr(GVariant) rank = NULL;
	g_autoptr(GVariant) affixes = NULL;
	g_autoptr(GVariant) difficulty = NULL;
	g_autoptr(GVariant) revenant = NULL;
	LfPrey *self;
	gint rank_value;
	gint difficulty_value;
	guint affix_mask;

	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (state == NULL || !g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "prey: expected a{sv}");
		return NULL;
	}
	if ((seed = require_field(state, "seed", G_VARIANT_TYPE_UINT32, error)) == NULL ||
	    (name = require_field(state, "name", G_VARIANT_TYPE_STRING, error)) == NULL ||
	    (kind_name = require_field(state, "kind-name", G_VARIANT_TYPE_STRING, error)) == NULL ||
	    (mobile_id = require_field(state, "mobile-id", G_VARIANT_TYPE_INT32, error)) == NULL ||
	    (humanoid = require_field(state, "humanoid", G_VARIANT_TYPE_BOOLEAN, error)) == NULL ||
	    (level = require_field(state, "level", G_VARIANT_TYPE_INT32, error)) == NULL ||
	    (rank = require_field(state, "rank", G_VARIANT_TYPE_STRING, error)) == NULL ||
	    (affixes = require_field(state, "affixes", G_VARIANT_TYPE_STRING, error)) == NULL ||
	    (difficulty = require_field(state, "difficulty", G_VARIANT_TYPE_STRING, error)) == NULL ||
	    (revenant = require_field(state, "revenant", G_VARIANT_TYPE_UINT32, error)) == NULL)
		return NULL;
	if (!lf_enum_from_nick(LF_TYPE_FOE_RANK, g_variant_get_string(rank, NULL), &rank_value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "prey: unknown rank \"%s\"",
		            g_variant_get_string(rank, NULL));
		return NULL;
	}
	if (!lf_enum_from_nick(LF_TYPE_HUNT_DIFFICULTY, g_variant_get_string(difficulty, NULL), &difficulty_value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "prey: unknown difficulty \"%s\"",
		            g_variant_get_string(difficulty, NULL));
		return NULL;
	}
	if (!lf_foe_affixes_from_string(g_variant_get_string(affixes, NULL), &affix_mask, error))
		return NULL;
	if (g_variant_get_string(name, NULL)[0] == '\0' || g_variant_get_int32(level) < 1 ||
	    g_variant_get_int32(level) > 100 || g_variant_get_int32(mobile_id) < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "prey: bad name, level or kind");
		return NULL;
	}
	self = g_new0(LfPrey, 1);
	self->ref_count = 1;
	self->seed = g_variant_get_uint32(seed);
	self->name = clip(g_variant_get_string(name, NULL));
	self->kind_name = clip(g_variant_get_string(kind_name, NULL));
	self->mobile_id = g_variant_get_int32(mobile_id);
	self->humanoid = g_variant_get_boolean(humanoid);
	self->level = g_variant_get_int32(level);
	self->rank = (LfFoeRank)rank_value;
	self->affixes = affix_mask;
	self->difficulty = (LfHuntDifficulty)difficulty_value;
	self->revenant_id = g_variant_get_uint32(revenant);
	return self;
}

/* =========================================================================
 * Labels and words
 * ========================================================================= */

const gchar *
lf_hunt_difficulty_get_label(LfHuntDifficulty difficulty)
{
	switch (difficulty) {
	case LF_HUNT_DIFFICULTY_HARD:
		return LF_N("Hard");
	case LF_HUNT_DIFFICULTY_NIGHTMARE:
		return LF_N("Nightmare");
	case LF_HUNT_DIFFICULTY_NORMAL:
	default:
		return LF_N("Normal");
	}
}

const gchar *
lf_hunt_sign_kind_get_label(LfHuntSignKind kind)
{
	switch (kind) {
	case LF_HUNT_SIGN_BLOOD:
		return LF_N("Blood trail");
	case LF_HUNT_SIGN_REMAINS:
		return LF_N("Remains");
	case LF_HUNT_SIGN_RUMOUR:
		return LF_N("Rumour");
	case LF_HUNT_SIGN_TRACKS:
	default:
		return LF_N("Tracks");
	}
}

/* our own lines, %s the bearing */
static const gchar *const tracks_lines[] = {
	LF_N("Fresh tracks, deep and wide apart. They lead %s."),
	LF_N("Broken branches and churned earth: it passed here, heading %s."),
	LF_N("Prints in the soft ground, no older than a day, going %s.")
};

static const gchar *const blood_lines[] = {
	LF_N("A trail of blood, still wet, winds away %s."),
	LF_N("Dark drops on the stones. Something wounded went %s."),
	LF_N("Bloodied grass, trampled flat, points %s.")
};

static const gchar *const remains_lines[] = {
	LF_N("The torn remains of its last kill. Its lair cannot be far, to the %s."),
	LF_N("Gnawed bones and scattered gear. The stench comes from the %s."),
	LF_N("What is left of a traveller. Whatever did this went %s.")
};

static const gchar *const rumour_lines[] = {
	LF_N("A drover swears he saw it at dusk, out to the %s."),
	LF_N("A hunter lowers her voice: it was last seen %s of here."),
	LF_N("Over a cup, a guard tells of a beast that prowls %s.")
};

gchar *
lf_hunt_make_sign_text(
	const LfPrey   *prey,
	LfHuntSignKind  kind,
	guint           index,
	const gchar    *bearing
){
	const gchar *const *lines;
	const gchar *line;
	guint n;

	g_return_val_if_fail(prey != NULL, NULL);

	switch (kind) {
	case LF_HUNT_SIGN_BLOOD:
		lines = blood_lines;
		n = G_N_ELEMENTS(blood_lines);
		break;
	case LF_HUNT_SIGN_REMAINS:
		lines = remains_lines;
		n = G_N_ELEMENTS(remains_lines);
		break;
	case LF_HUNT_SIGN_RUMOUR:
		lines = rumour_lines;
		n = G_N_ELEMENTS(rumour_lines);
		break;
	case LF_HUNT_SIGN_TRACKS:
	default:
		lines = tracks_lines;
		n = G_N_ELEMENTS(tracks_lines);
		break;
	}
	line = lf_tr(lines[lf_hunt_hash(prey->seed, SALT_TEXT, index * 4u + (guint)kind) % n]);
	if (bearing == NULL || strcmp(bearing, "here") == 0)
		return g_strdup_printf(LF_TR("%s: it is close now. Be ready."), lf_tr(lf_hunt_sign_kind_get_label(kind)));
	/* the lines are ours and hold one "%s": the bearing goes there
	 * (spliced, never used as a format) */
	{
		GString *text;
		const gchar *mark;

		text = g_string_new(lf_tr(lf_hunt_sign_kind_get_label(kind)));
		g_string_append(text, ": ");
		mark = strstr(line, "%s");
		if (mark == NULL) {
			g_string_append(text, line);
		} else {
			g_string_append_len(text, line, (gssize)(mark - line));
			g_string_append(text, lf_tr(bearing));
			g_string_append(text, mark + 2);
		}
		return g_string_free(text, FALSE);
	}
}

const gchar *
lf_hunt_bearing(
	gdouble dx,
	gdouble dz
){
	static const gchar *const points[] = {
		LF_N("east"), LF_N("north-east"), LF_N("north"), LF_N("north-west"),
		LF_N("west"), LF_N("south-west"), LF_N("south"), LF_N("south-east")
	};
	gdouble angle;
	gint sector;

	if (fabs(dx) < 1e-6 && fabs(dz) < 1e-6)
		return LF_N("here");
	/* +X east, +Z north (Daggerfall world coordinates) */
	angle = atan2(dz, dx);
	if (angle < 0.0)
		angle += 2.0 * G_PI;
	sector = (gint)floor(angle / (G_PI / 4.0) + 0.5) % 8;
	return points[sector];
}

/* =========================================================================
 * Prey strength
 * ========================================================================= */

gint
lf_hunt_prey_level(
	gint             player_level,
	LfHuntDifficulty difficulty
){
	gint over;

	switch (difficulty) {
	case LF_HUNT_DIFFICULTY_HARD:
		over = 3;
		break;
	case LF_HUNT_DIFFICULTY_NIGHTMARE:
		over = 5;
		break;
	case LF_HUNT_DIFFICULTY_NORMAL:
	default:
		over = 1;
		break;
	}
	return CLAMP(MAX(player_level, 1) + over, 1, 100);
}

LfFoeRank
lf_hunt_prey_rank(LfHuntDifficulty difficulty)
{
	return difficulty == LF_HUNT_DIFFICULTY_NORMAL ? LF_FOE_RANK_ELITE : LF_FOE_RANK_CHAMPION;
}

guint
lf_hunt_prey_affix_count(
	gint             level,
	LfHuntDifficulty difficulty
){
	guint count;

	if (difficulty == LF_HUNT_DIFFICULTY_NORMAL)
		return 0;
	count = lf_foe_affixes_for_level(level);
	if (difficulty == LF_HUNT_DIFFICULTY_NIGHTMARE)
		count++;
	return CLAMP(count, 1u, 3u);
}

gdouble
lf_hunt_health_scale(LfHuntDifficulty difficulty)
{
	switch (difficulty) {
	case LF_HUNT_DIFFICULTY_HARD:
		return 1.4;
	case LF_HUNT_DIFFICULTY_NIGHTMARE:
		return 2.0;
	case LF_HUNT_DIFFICULTY_NORMAL:
	default:
		return 1.0;
	}
}

gdouble
lf_hunt_damage_scale(LfHuntDifficulty difficulty)
{
	switch (difficulty) {
	case LF_HUNT_DIFFICULTY_HARD:
		return 1.15;
	case LF_HUNT_DIFFICULTY_NIGHTMARE:
		return 1.35;
	case LF_HUNT_DIFFICULTY_NORMAL:
	default:
		return 1.0;
	}
}

/* =========================================================================
 * Signs
 * ========================================================================= */

guint
lf_hunt_signs_needed(LfHuntDifficulty difficulty)
{
	switch (difficulty) {
	case LF_HUNT_DIFFICULTY_HARD:
		return 4;
	case LF_HUNT_DIFFICULTY_NIGHTMARE:
		return 5;
	case LF_HUNT_DIFFICULTY_NORMAL:
	default:
		return 3;
	}
}

void
lf_hunt_lair_offset(
	guint32  seed,
	gdouble *out_dx,
	gdouble *out_dz
){
	gdouble bearing;
	gdouble metres;

	g_return_if_fail(out_dx != NULL && out_dz != NULL);

	bearing = unit_of(lf_hunt_hash(seed, SALT_LAIR_BEARING, 0)) * 2.0 * G_PI;
	metres = LF_HUNT_LAIR_MIN_METRES +
	         unit_of(lf_hunt_hash(seed, SALT_LAIR_DISTANCE, 0)) * (LF_HUNT_LAIR_MAX_METRES - LF_HUNT_LAIR_MIN_METRES);
	*out_dx = cos(bearing) * metres * LF_HUNT_WORLD_UNITS_PER_METRE;
	*out_dz = sin(bearing) * metres * LF_HUNT_WORLD_UNITS_PER_METRE;
}

void
lf_hunt_sign_position(
	guint32  seed,
	guint    index,
	gdouble  start_x,
	gdouble  start_z,
	gdouble  lair_x,
	gdouble  lair_z,
	gdouble *out_x,
	gdouble *out_z
){
	gdouble dx;
	gdouble dz;
	gdouble left;
	gdouble aside;
	gdouble length;

	g_return_if_fail(out_x != NULL && out_z != NULL);

	/* the way from the lair back to the board, shrunk once a sign */
	left = pow(LF_HUNT_SIGN_SHRINK, (gdouble)(index + 1));
	dx = (start_x - lair_x) * left;
	dz = (start_z - lair_z) * left;
	length = sqrt(dx * dx + dz * dz);

	/* set aside across the line, up to a sixth of the distance left */
	aside = (unit_of(lf_hunt_hash(seed, SALT_SIGN_ASIDE, index)) * 2.0 - 1.0) / 6.0;
	*out_x = lair_x + dx;
	*out_z = lair_z + dz;
	if (length > 1e-6) {
		*out_x += -dz * aside;
		*out_z += dx * aside;
	}
}

gdouble
lf_hunt_search_radius(
	gdouble start_distance,
	guint   signs_found,
	guint   signs_needed
){
	if (signs_found >= signs_needed || start_distance <= 0.0)
		return 0.0;
	return start_distance * pow(LF_HUNT_SIGN_SHRINK, (gdouble)signs_found) * 1.2;
}

LfHuntSignKind
lf_hunt_sign_kind(
	guint32 seed,
	guint   index,
	guint   signs_needed
){
	/* the last sign is its kill; the one before often blood */
	if (signs_needed > 0 && index + 1 >= signs_needed)
		return LF_HUNT_SIGN_REMAINS;
	if (signs_needed > 1 && index + 2 == signs_needed)
		return lf_hunt_hash(seed, SALT_SIGN_KIND, index) % 3 != 0 ? LF_HUNT_SIGN_BLOOD : LF_HUNT_SIGN_TRACKS;
	return lf_hunt_hash(seed, SALT_SIGN_KIND, index) % 4 == 0 ? LF_HUNT_SIGN_BLOOD : LF_HUNT_SIGN_TRACKS;
}

/* =========================================================================
 * Torment
 * ========================================================================= */

guint64
lf_hunt_torment_interval(
	LfHuntDifficulty difficulty,
	guint32          seed,
	guint            index
){
	guint64 low;
	guint64 span;

	switch (difficulty) {
	case LF_HUNT_DIFFICULTY_HARD:
		low = 3 * 3600;
		span = 2 * 3600;
		break;
	case LF_HUNT_DIFFICULTY_NIGHTMARE:
		low = 5400;
		span = 3600;
		break;
	case LF_HUNT_DIFFICULTY_NORMAL:
	default:
		return 0;
	}
	return low + (guint64)lf_hunt_hash(seed, SALT_TORMENT_TIME, index) % (span + 1);
}

LfHuntTorment
lf_hunt_torment_kind(
	LfHuntDifficulty difficulty,
	guint32          seed,
	guint            index
){
	guint32 roll;
	guint minions;

	roll = lf_hunt_hash(seed, SALT_TORMENT_KIND, index) % 5u;
	minions = difficulty == LF_HUNT_DIFFICULTY_NIGHTMARE ? 3u : 2u;
	if (roll < minions)
		return LF_HUNT_TORMENT_MINIONS;
	/* the rest: hobble, unnerve, theft by a second draw */
	switch ((lf_hunt_hash(seed, SALT_TORMENT_KIND, index + 0x10000u) >> 8) % 3u) {
	case 0:
		return LF_HUNT_TORMENT_HOBBLE;
	case 1:
		return LF_HUNT_TORMENT_UNNERVE;
	default:
		return LF_HUNT_TORMENT_THEFT;
	}
}

guint
lf_hunt_minion_count(LfHuntDifficulty difficulty)
{
	switch (difficulty) {
	case LF_HUNT_DIFFICULTY_HARD:
		return 2;
	case LF_HUNT_DIFFICULTY_NIGHTMARE:
		return 3;
	case LF_HUNT_DIFFICULTY_NORMAL:
	default:
		return 0;
	}
}

gint
lf_hunt_theft_amount(
	LfHuntDifficulty difficulty,
	gint             gold,
	gint             level
){
	gint amount;

	if (gold <= 0)
		return 0;
	switch (difficulty) {
	case LF_HUNT_DIFFICULTY_HARD:
		amount = gold / 20;
		break;
	case LF_HUNT_DIFFICULTY_NIGHTMARE:
		amount = gold / 10;
		break;
	case LF_HUNT_DIFFICULTY_NORMAL:
	default:
		return 0;
	}
	return CLAMP(amount, 1, MAX(level, 1) * 40);
}

/* =========================================================================
 * Ambush and rewards
 * ========================================================================= */

gint
lf_hunt_ambush_per_mille(LfHuntDifficulty difficulty)
{
	switch (difficulty) {
	case LF_HUNT_DIFFICULTY_HARD:
		return 500;
	case LF_HUNT_DIFFICULTY_NIGHTMARE:
		return 800;
	case LF_HUNT_DIFFICULTY_NORMAL:
	default:
		return 250;
	}
}

gboolean
lf_hunt_ambush_roll(
	LfHuntDifficulty difficulty,
	guint32          seed,
	guint            attempt
){
	return (gint)(lf_hunt_hash(seed, SALT_AMBUSH, attempt) % 1000u) < lf_hunt_ambush_per_mille(difficulty);
}

gint
lf_hunt_ambush_blow(
	LfHuntDifficulty difficulty,
	gint             max_health
){
	gint blow;

	switch (difficulty) {
	case LF_HUNT_DIFFICULTY_HARD:
		blow = max_health / 10;
		break;
	case LF_HUNT_DIFFICULTY_NIGHTMARE:
		blow = max_health * 3 / 20;
		break;
	case LF_HUNT_DIFFICULTY_NORMAL:
	default:
		blow = max_health / 20;
		break;
	}
	return MAX(blow, 1);
}

gint
lf_hunt_reward_currency(
	LfHuntDifficulty difficulty,
	LfHuntOutcome    outcome,
	gint             revenant_grade
){
	gint marks;

	switch (difficulty) {
	case LF_HUNT_DIFFICULTY_HARD:
		marks = 25;
		break;
	case LF_HUNT_DIFFICULTY_NIGHTMARE:
		marks = 50;
		break;
	case LF_HUNT_DIFFICULTY_NORMAL:
	default:
		marks = 10;
		break;
	}
	marks += MAX(revenant_grade, 0) * 5;
	if (outcome == LF_HUNT_OUTCOME_SLAIN)
		return marks;
	if (outcome == LF_HUNT_OUTCOME_SPARED)
		return marks / 2;
	return 0;
}

gint
lf_hunt_reward_gold(
	LfHuntDifficulty difficulty,
	gint             level
){
	gint per_level;

	switch (difficulty) {
	case LF_HUNT_DIFFICULTY_HARD:
		per_level = 80;
		break;
	case LF_HUNT_DIFFICULTY_NIGHTMARE:
		per_level = 160;
		break;
	case LF_HUNT_DIFFICULTY_NORMAL:
	default:
		per_level = 40;
		break;
	}
	return per_level * CLAMP(level, 1, 100);
}

LfItemTier
lf_hunt_reward_tier(LfHuntDifficulty difficulty)
{
	switch (difficulty) {
	case LF_HUNT_DIFFICULTY_HARD:
		return LF_ITEM_TIER_EPIC;
	case LF_HUNT_DIFFICULTY_NIGHTMARE:
		return LF_ITEM_TIER_LEGENDARY;
	case LF_HUNT_DIFFICULTY_NORMAL:
	default:
		return LF_ITEM_TIER_RARE;
	}
}
