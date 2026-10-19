/*
 * lf-revenant.c - one revenant of a feud, and the feud's rules
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M12 unit U12.3.  Daggerfall Online (MIT) remembers a special foe that
 * killed the player or got away (systems/revenant/revenant.js): a name
 * of its own, a rank that rises with each deed, health and blows that
 * grow per rank, a return one to three days later, a taunt, a trophy.
 * The shape is re-derived here on our own numbers, lists and lines (no
 * code copied); see docs/entity/revenants.org and docs/licenses.org.
 */

#include "librefall.h"
#include "foes/lf-revenant-private.h"

#include <string.h>

G_DEFINE_ENUM_TYPE(LfRevenantDeed, lf_revenant_deed,
	G_DEFINE_ENUM_VALUE(LF_REVENANT_DEED_SLEW, "slew"),
	G_DEFINE_ENUM_VALUE(LF_REVENANT_DEED_FLED, "fled"))

G_DEFINE_ENUM_TYPE(LfRevenantState, lf_revenant_state,
	G_DEFINE_ENUM_VALUE(LF_REVENANT_STATE_BIDING, "biding"),
	G_DEFINE_ENUM_VALUE(LF_REVENANT_STATE_OUT, "out"),
	G_DEFINE_ENUM_VALUE(LF_REVENANT_STATE_YIELDED, "yielded"),
	G_DEFINE_ENUM_VALUE(LF_REVENANT_STATE_ENDED, "ended"))

G_DEFINE_ENUM_TYPE(LfRevenantEnd, lf_revenant_end,
	G_DEFINE_ENUM_VALUE(LF_REVENANT_END_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_REVENANT_END_SLAIN, "slain"),
	G_DEFINE_ENUM_VALUE(LF_REVENANT_END_SPARED, "spared"),
	G_DEFINE_ENUM_VALUE(LF_REVENANT_END_LAIR_CLEARED, "lair-cleared"),
	G_DEFINE_ENUM_VALUE(LF_REVENANT_END_DIED, "died"),
	G_DEFINE_ENUM_VALUE(LF_REVENANT_END_FORGOTTEN, "forgotten"))

G_DEFINE_ENUM_TYPE(LfRevenantMercy, lf_revenant_mercy,
	G_DEFINE_ENUM_VALUE(LF_REVENANT_MERCY_ALLY, "ally"),
	G_DEFINE_ENUM_VALUE(LF_REVENANT_MERCY_NEMESIS, "nemesis"))

G_DEFINE_ENUM_TYPE(LfRevenantHabit, lf_revenant_habit,
	G_DEFINE_ENUM_VALUE(LF_REVENANT_HABIT_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_REVENANT_HABIT_MELEE, "melee"),
	G_DEFINE_ENUM_VALUE(LF_REVENANT_HABIT_RANGED, "ranged"),
	G_DEFINE_ENUM_VALUE(LF_REVENANT_HABIT_MAGIC, "magic"))

G_DEFINE_BOXED_TYPE(LfRevenant, lf_revenant, lf_revenant_ref, lf_revenant_unref)

/* the longest name or text field a record keeps */
#define TEXT_MAX (96)

/* =========================================================================
 * Lists (our own words)
 * ========================================================================= */

static const gchar *const slew_epithets[] = {
	"Butcher", "Widowmaker", "Gravedigger", "Grim", "Reaper", "Bane of %s", "Slayer of %s", "Bloodied"
};

static const gchar *const fled_epithets[] = {
	"Scarred", "Unbowed", "Elusive", "Runaway", "Twice-Shy", "Hunted", "Limping", "Wary"
};

static const gchar *const risen_epithets[] = {
	"Thrice-Risen", "Undying", "Relentless", "Unforgiving", "Avenger", "Grudge-Bearer", "Ever-Returning",
	"Nemesis of %s"
};

/* a person's returns: by the last deed, then the risen ones' */
static const gchar *const slew_taunts[] = {
	"Back again, %s? I remember how you fell.",
	"I put you in the ground once, %s. The ground is patient.",
	"You still owe me the rest of that fight."
};

static const gchar *const fled_taunts[] = {
	"You let me go, %s. That was your mistake.",
	"I ran once. I have been running towards you ever since.",
	"I carry your mark, %s. Now you will carry mine."
};

static const gchar *const risen_taunts[] = {
	"However many times you strike me down, %s, I come back.",
	"Every scar you gave me made me stronger.",
	"This is how it ends, %s: with you, every time."
};

/* a beast's manner as it returns */
static const gchar *const beast_taunts[] = {
	"%s bares its teeth: it remembers you.",
	"%s circles, low and wary: it has not forgotten.",
	"%s lets out a long howl: it knows you."
};

static const gchar *const pleas[] = {
	"Enough... enough. Finish it, or let me go.",
	"You have beaten me. I will not beg twice.",
	"Spare me and you will not see me again. Perhaps."
};

static const gchar *const trophy_nouns[] = {
	"Grudge", "Reckoning", "Requiem", "Spite", "Oath", "Last Word", "Memory", "Bane"
};

/* G9: the later arc's words (our own) */
static const gchar *const person_signatures[] = {
	"Widowmaker", "Gravecutter", "Oathbreaker", "Red Harvest", "Debt Collector", "Last Rites",
	"Ashen Verdict", "Kinslayer's Cut"
};

static const gchar *const beast_signatures[] = {
	"Rending Lunge", "Throat Seeker", "Bone Breaker", "Gutting Rake", "Crushing Maw", "Hamstring Bite",
	"Skull Rattler", "Blood Frenzy"
};

static const gchar *const habit_words[] = { "fighting", "steel", "arrows", "spells" };


/* =========================================================================
 * Hashing
 * ========================================================================= */

/* FNV-1a over two words */
static guint32
mix(
	guint32 a,
	guint32 b
){
	guint32 h;
	guint i;

	h = 2166136261u;
	for (i = 0; i < 4; i++) {
		h ^= (a >> (i * 8)) & 0xffu;
		h *= 16777619u;
	}
	for (i = 0; i < 4; i++) {
		h ^= (b >> (i * 8)) & 0xffu;
		h *= 16777619u;
	}
	return h;
}

guint32
lf_revenant_seed(
	guint64 load_id,
	gint    mobile_id,
	guint64 game_seconds
){
	guint32 h;

	h = mix((guint32)(load_id & 0xffffffffu), (guint32)(load_id >> 32));
	h = mix(h, (guint32)mobile_id);
	return mix(h, (guint32)(game_seconds & 0xffffffffu));
}

/* =========================================================================
 * The record
 * ========================================================================= */

LfRevenant *
lf_revenant_new_blank(void)
{
	LfRevenant *self;

	self = g_new0(LfRevenant, 1);
	self->ref_count = 1;
	self->given = g_strdup("");
	self->name = g_strdup("");
	self->kind_name = g_strdup("");
	self->grade = 1;
	self->rank = LF_FOE_RANK_PLAIN;
	self->level = 1;
	self->origin_x = -1;
	self->origin_y = -1;
	self->lair_x = -1;
	self->lair_y = -1;
	self->habit = LF_REVENANT_HABIT_NONE;
	return self;
}

LfRevenant *
lf_revenant_copy(const LfRevenant *self)
{
	LfRevenant *copy;

	g_return_val_if_fail(self != NULL, NULL);

	copy = g_new0(LfRevenant, 1);
	*copy = *self;
	copy->ref_count = 1;
	copy->given = g_strdup(self->given);
	copy->name = g_strdup(self->name);
	copy->kind_name = g_strdup(self->kind_name);
	copy->lair_name = g_strdup(self->lair_name);
	copy->trophy = g_strdup(self->trophy);
	copy->space_key = g_strdup(self->space_key);
	return copy;
}

LfRevenant *
lf_revenant_ref(LfRevenant *self)
{
	g_return_val_if_fail(self != NULL, NULL);

	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_revenant_unref(LfRevenant *self)
{
	g_return_if_fail(self != NULL);

	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->given);
	g_free(self->name);
	g_free(self->kind_name);
	g_free(self->lair_name);
	g_free(self->trophy);
	g_free(self->space_key);
	g_free(self);
}

guint
lf_revenant_get_id(const LfRevenant *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->id;
}

guint
lf_revenant_get_revision(const LfRevenant *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->revision;
}

guint32
lf_revenant_get_seed(const LfRevenant *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->seed;
}

const gchar *
lf_revenant_get_name(const LfRevenant *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->name;
}

const gchar *
lf_revenant_get_given(const LfRevenant *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->given;
}

const gchar *
lf_revenant_get_kind_name(const LfRevenant *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->kind_name;
}

gint
lf_revenant_get_mobile_id(const LfRevenant *self)
{
	g_return_val_if_fail(self != NULL, -1);
	return self->mobile_id;
}

gboolean
lf_revenant_is_humanoid(const LfRevenant *self)
{
	g_return_val_if_fail(self != NULL, FALSE);
	return self->humanoid;
}

gint
lf_revenant_get_level(const LfRevenant *self)
{
	g_return_val_if_fail(self != NULL, 1);
	return self->level;
}

gint
lf_revenant_get_grade(const LfRevenant *self)
{
	g_return_val_if_fail(self != NULL, 1);
	return self->grade;
}

LfFoeRank
lf_revenant_get_rank(const LfRevenant *self)
{
	g_return_val_if_fail(self != NULL, LF_FOE_RANK_PLAIN);
	return self->rank;
}

guint
lf_revenant_get_affixes(const LfRevenant *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->affixes;
}

LfRevenantDeed
lf_revenant_get_deed(const LfRevenant *self)
{
	g_return_val_if_fail(self != NULL, LF_REVENANT_DEED_SLEW);
	return self->deed;
}

LfRevenantState
lf_revenant_get_state(const LfRevenant *self)
{
	g_return_val_if_fail(self != NULL, LF_REVENANT_STATE_ENDED);
	return self->state;
}

LfRevenantEnd
lf_revenant_get_end(const LfRevenant *self)
{
	g_return_val_if_fail(self != NULL, LF_REVENANT_END_NONE);
	return self->end;
}

gboolean
lf_revenant_is_living(const LfRevenant *self)
{
	g_return_val_if_fail(self != NULL, FALSE);
	return self->state != LF_REVENANT_STATE_ENDED;
}

guint
lf_revenant_get_kills(const LfRevenant *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->kills;
}

guint
lf_revenant_get_escapes(const LfRevenant *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->escapes;
}

guint
lf_revenant_get_returns(const LfRevenant *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->returns;
}

guint64
lf_revenant_get_born(const LfRevenant *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->born;
}

guint64
lf_revenant_get_due(const LfRevenant *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->due;
}

gboolean
lf_revenant_get_origin(
	const LfRevenant *self,
	gint             *map_x,
	gint             *map_y
){
	g_return_val_if_fail(self != NULL, FALSE);

	if (map_x != NULL)
		*map_x = self->has_origin ? self->origin_x : -1;
	if (map_y != NULL)
		*map_y = self->has_origin ? self->origin_y : -1;
	return self->has_origin;
}

const gchar *
lf_revenant_get_lair(
	const LfRevenant *self,
	gint             *map_x,
	gint             *map_y
){
	g_return_val_if_fail(self != NULL, NULL);

	if (map_x != NULL)
		*map_x = self->lair_name != NULL ? self->lair_x : -1;
	if (map_y != NULL)
		*map_y = self->lair_name != NULL ? self->lair_y : -1;
	return self->lair_name;
}

const gchar *
lf_revenant_get_trophy(const LfRevenant *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->trophy;
}

guint
lf_revenant_get_told(const LfRevenant *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->told;
}

guint64
lf_revenant_get_load_id(const LfRevenant *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->load_id;
}

/* =========================================================================
 * Saved records
 * ========================================================================= */

GVariant *
lf_revenant_save_state(const LfRevenant *self)
{
	g_autofree gchar *affixes = NULL;
	GVariantBuilder builder;

	g_return_val_if_fail(self != NULL, NULL);

	affixes = lf_foe_affixes_to_string(self->affixes);
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "id", g_variant_new_uint32(self->id));
	g_variant_builder_add(&builder, "{sv}", "revision", g_variant_new_uint32(self->revision));
	g_variant_builder_add(&builder, "{sv}", "seed", g_variant_new_uint32(self->seed));
	g_variant_builder_add(&builder, "{sv}", "given", g_variant_new_string(self->given));
	g_variant_builder_add(&builder, "{sv}", "name", g_variant_new_string(self->name));
	g_variant_builder_add(&builder, "{sv}", "kind-name", g_variant_new_string(self->kind_name));
	g_variant_builder_add(&builder, "{sv}", "mobile-id", g_variant_new_int32(self->mobile_id));
	g_variant_builder_add(&builder, "{sv}", "humanoid", g_variant_new_boolean(self->humanoid));
	g_variant_builder_add(&builder, "{sv}", "level", g_variant_new_int32(self->level));
	g_variant_builder_add(&builder, "{sv}", "grade", g_variant_new_int32(self->grade));
	g_variant_builder_add(&builder, "{sv}", "rank",
	                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_FOE_RANK, (gint)self->rank)));
	g_variant_builder_add(&builder, "{sv}", "affixes", g_variant_new_string(affixes));
	g_variant_builder_add(&builder, "{sv}", "deed",
	                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_REVENANT_DEED, (gint)self->deed)));
	g_variant_builder_add(&builder, "{sv}", "state",
	                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_REVENANT_STATE, (gint)self->state)));
	g_variant_builder_add(&builder, "{sv}", "end",
	                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_REVENANT_END, (gint)self->end)));
	g_variant_builder_add(&builder, "{sv}", "kills", g_variant_new_uint32(self->kills));
	g_variant_builder_add(&builder, "{sv}", "escapes", g_variant_new_uint32(self->escapes));
	g_variant_builder_add(&builder, "{sv}", "returns", g_variant_new_uint32(self->returns));
	g_variant_builder_add(&builder, "{sv}", "born", g_variant_new_uint64(self->born));
	g_variant_builder_add(&builder, "{sv}", "due", g_variant_new_uint64(self->due));
	if (self->has_origin) {
		g_variant_builder_add(&builder, "{sv}", "origin-x", g_variant_new_int32(self->origin_x));
		g_variant_builder_add(&builder, "{sv}", "origin-y", g_variant_new_int32(self->origin_y));
	}
	if (self->lair_name != NULL) {
		g_variant_builder_add(&builder, "{sv}", "lair-name", g_variant_new_string(self->lair_name));
		g_variant_builder_add(&builder, "{sv}", "lair-x", g_variant_new_int32(self->lair_x));
		g_variant_builder_add(&builder, "{sv}", "lair-y", g_variant_new_int32(self->lair_y));
	}
	if (self->trophy != NULL)
		g_variant_builder_add(&builder, "{sv}", "trophy", g_variant_new_string(self->trophy));
	if (self->load_id != 0 && self->space_key != NULL) {
		g_variant_builder_add(&builder, "{sv}", "load-id", g_variant_new_uint64(self->load_id));
		g_variant_builder_add(&builder, "{sv}", "space-key", g_variant_new_string(self->space_key));
	}
	/* G9 (revenants section 2): the arc's learned habit and found weakness */
	g_variant_builder_add(&builder, "{sv}", "habit",
	                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_REVENANT_HABIT, (gint)self->habit)));
	g_variant_builder_add(&builder, "{sv}", "weakness-known", g_variant_new_boolean(self->weakness_known));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* a text field: present, printable, at most TEXT_MAX bytes */
static gboolean
read_text(
	GVariant     *state,
	const gchar  *key,
	gboolean      required,
	gchar       **out,
	GError      **error
){
	const gchar *text;

	*out = NULL;
	if (!g_variant_lookup(state, key, "&s", &text)) {
		if (!required)
			return TRUE;
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "revenant: \"%s\" is missing", key);
		return FALSE;
	}
	if (strlen(text) > TEXT_MAX || !g_utf8_validate(text, -1, NULL)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "revenant: \"%s\" is not a short text", key);
		return FALSE;
	}
	*out = g_strdup(text);
	return TRUE;
}

/* is @key in the dictionary at all (of any type)? */
static gboolean
has_key(
	GVariant    *state,
	const gchar *key
){
	g_autoptr(GVariant) value = NULL;

	value = g_variant_lookup_value(state, key, NULL);
	return value != NULL;
}

/* an enum field by its nick */
static gboolean
read_nick(
	GVariant     *state,
	const gchar  *key,
	GType         type,
	gint         *out,
	GError      **error
){
	const gchar *nick;

	if (!g_variant_lookup(state, key, "&s", &nick) || !lf_enum_from_nick(type, nick, out)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "revenant: \"%s\" is missing or unknown", key);
		return FALSE;
	}
	return TRUE;
}

LfRevenant *
lf_revenant_new_from_state(
	GVariant  *state,
	GError   **error
){
	g_autoptr(LfRevenant) self = NULL;
	g_autofree gchar *affixes = NULL;
	gint value;

	g_return_val_if_fail(state != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "revenant: a record is not a dictionary");
		return NULL;
	}
	self = lf_revenant_new_blank();
	g_clear_pointer(&self->given, g_free);
	g_clear_pointer(&self->name, g_free);
	g_clear_pointer(&self->kind_name, g_free);

	/* --- identity --- */
	if (!g_variant_lookup(state, "id", "u", &self->id) || self->id == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "revenant: \"id\" is missing or 0");
		return NULL;
	}
	if (!g_variant_lookup(state, "revision", "u", &self->revision) ||
	    !g_variant_lookup(state, "seed", "u", &self->seed) ||
	    !g_variant_lookup(state, "mobile-id", "i", &self->mobile_id) ||
	    !g_variant_lookup(state, "humanoid", "b", &self->humanoid) ||
	    !g_variant_lookup(state, "level", "i", &self->level) ||
	    !g_variant_lookup(state, "grade", "i", &self->grade) ||
	    !g_variant_lookup(state, "kills", "u", &self->kills) ||
	    !g_variant_lookup(state, "escapes", "u", &self->escapes) ||
	    !g_variant_lookup(state, "returns", "u", &self->returns) ||
	    !g_variant_lookup(state, "born", "t", &self->born) ||
	    !g_variant_lookup(state, "due", "t", &self->due)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "revenant %u: a field is missing or mistyped",
		            self->id);
		return NULL;
	}
	if (self->grade < 1 || self->grade > LF_REVENANT_MAX_GRADE || self->level < 1 || self->level > 100 ||
	    self->mobile_id < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "revenant %u: grade, level or kind out of range",
		            self->id);
		return NULL;
	}

	/* --- names --- */
	if (!read_text(state, "given", TRUE, &self->given, error) ||
	    !read_text(state, "name", TRUE, &self->name, error) ||
	    !read_text(state, "kind-name", TRUE, &self->kind_name, error) ||
	    !read_text(state, "affixes", TRUE, &affixes, error) ||
	    !read_text(state, "trophy", FALSE, &self->trophy, error) ||
	    !read_text(state, "lair-name", FALSE, &self->lair_name, error) ||
	    !read_text(state, "space-key", FALSE, &self->space_key, error))
		return NULL;
	if (self->name[0] == '\0') {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "revenant %u: an empty name", self->id);
		return NULL;
	}
	if (!lf_foe_affixes_from_string(affixes, &self->affixes, error))
		return NULL;

	/* --- enums --- */
	if (!read_nick(state, "rank", LF_TYPE_FOE_RANK, &value, error))
		return NULL;
	self->rank = (LfFoeRank)value;
	if (!read_nick(state, "deed", LF_TYPE_REVENANT_DEED, &value, error))
		return NULL;
	self->deed = (LfRevenantDeed)value;
	if (!read_nick(state, "state", LF_TYPE_REVENANT_STATE, &value, error))
		return NULL;
	self->state = (LfRevenantState)value;
	if (!read_nick(state, "end", LF_TYPE_REVENANT_END, &value, error))
		return NULL;
	self->end = (LfRevenantEnd)value;
	if ((self->state == LF_REVENANT_STATE_ENDED) != (self->end != LF_REVENANT_END_NONE)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "revenant %u: state and end disagree", self->id);
		return NULL;
	}

	/* --- places --- */
	if (g_variant_lookup(state, "origin-x", "i", &self->origin_x) &&
	    g_variant_lookup(state, "origin-y", "i", &self->origin_y))
		self->has_origin = TRUE;
	else
		self->origin_x = self->origin_y = -1;
	if (self->lair_name != NULL &&
	    (!g_variant_lookup(state, "lair-x", "i", &self->lair_x) ||
	     !g_variant_lookup(state, "lair-y", "i", &self->lair_y))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "revenant %u: a lair without its pixel", self->id);
		return NULL;
	}
	if (self->space_key != NULL && !g_variant_lookup(state, "load-id", "t", &self->load_id))
		g_clear_pointer(&self->space_key, g_free);

	/* --- G9: the arc (optional: a ledger file of the first layout has
	 * neither, and the save step of section 2 adds them) --- */
	if (g_variant_lookup(state, "habit", "&s", NULL)) {
		if (!read_nick(state, "habit", LF_TYPE_REVENANT_HABIT, &value, error))
			return NULL;
		self->habit = (LfRevenantHabit)value;
	} else if (has_key(state, "habit")) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "revenant %u: \"habit\" is not a text", self->id);
		return NULL;
	}
	if (has_key(state, "weakness-known") &&
	    !g_variant_lookup(state, "weakness-known", "b", &self->weakness_known)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "revenant %u: \"weakness-known\" is not a boolean",
		            self->id);
		return NULL;
	}
	return (LfRevenant *)g_steal_pointer(&self);
}

/* =========================================================================
 * Rules
 * ========================================================================= */

LfFoeRank
lf_revenant_rank_for_grade(
	LfFoeRank rank,
	gint      grade
){
	if (rank == LF_FOE_RANK_CHAMPION || grade >= LF_REVENANT_CHAMPION_GRADE)
		return LF_FOE_RANK_CHAMPION;
	return LF_FOE_RANK_ELITE;
}

gdouble
lf_revenant_health_scale(gint grade)
{
	return 1.0 + LF_REVENANT_HEALTH_PER_GRADE * (gdouble)CLAMP(grade, 0, LF_REVENANT_MAX_GRADE);
}

gdouble
lf_revenant_damage_scale(gint grade)
{
	return 1.0 + LF_REVENANT_DAMAGE_PER_GRADE * (gdouble)CLAMP(grade, 0, LF_REVENANT_MAX_GRADE);
}

gint
lf_revenant_level_for_grade(
	gint level,
	gint grade
){
	return CLAMP(level + LF_REVENANT_LEVEL_PER_GRADE * CLAMP(grade, 0, LF_REVENANT_MAX_GRADE), 1, 100);
}

guint
lf_revenant_band_size(gint grade)
{
	return (guint)CLAMP(grade - 1, 0, LF_REVENANT_BAND_MAX);
}

/* fills the "%s" slots of @pattern with @value (the lists are ours, never
 * format strings handed to printf) */
static gchar *
subst(
	const gchar *pattern,
	const gchar *value
){
	GString *text;

	text = g_string_new(pattern);
	g_string_replace(text, "%s", value, 0);
	return g_string_free(text, FALSE);
}

/* fills a "%s" slot with @player (or "you") */
static gchar *
fill(
	const gchar *pattern,
	const gchar *player
){
	return subst(pattern, player != NULL && player[0] != '\0' ? player : "you");
}

gchar *
lf_revenant_make_epithet(
	LfRevenantDeed  deed,
	gint            grade,
	guint32         seed,
	const gchar    *player
){
	const gchar *const *list;
	guint length;
	guint32 h;

	if (grade >= LF_REVENANT_CHAMPION_GRADE) {
		list = risen_epithets;
		length = G_N_ELEMENTS(risen_epithets);
	} else if (deed == LF_REVENANT_DEED_FLED) {
		list = fled_epithets;
		length = G_N_ELEMENTS(fled_epithets);
	} else {
		list = slew_epithets;
		length = G_N_ELEMENTS(slew_epithets);
	}
	h = mix(seed, 0x5eed0000u + (guint32)grade);
	return fill(list[h % length], player);
}

gchar *
lf_revenant_make_given(
	gboolean humanoid,
	guint32  seed
){
	g_autofree gchar *name = NULL;
	const gchar *cut;

	/* the naming rule's given name: the part before " the " */
	name = lf_foe_make_name(LF_FOE_RANK_ELITE, 0, humanoid, seed);
	cut = strstr(name, " the ");
	if (cut == NULL)
		return g_strdup(name);
	return g_strndup(name, (gsize)(cut - name));
}

void
lf_revenant_rename(
	LfRevenant  *self,
	const gchar *player
){
	g_autofree gchar *epithet = NULL;

	g_return_if_fail(self != NULL);

	if (self->given == NULL || self->given[0] == '\0') {
		g_free(self->given);
		self->given = lf_revenant_make_given(self->humanoid, self->seed);
	}
	epithet = lf_revenant_make_epithet(self->deed, self->grade, self->seed, player);
	g_free(self->name);
	self->name = g_strdup_printf("%s the %s", self->given, epithet);
}

gchar *
lf_revenant_make_taunt(
	const LfRevenant *self,
	const gchar      *player
){
	g_autofree gchar *words = NULL;
	const gchar *const *list;
	guint length;
	guint32 h;

	g_return_val_if_fail(self != NULL, NULL);

	h = mix(self->seed, 0x7a00u + self->returns);
	if (!self->humanoid)
		return subst(beast_taunts[h % G_N_ELEMENTS(beast_taunts)], self->name);
	if (self->grade >= LF_REVENANT_CHAMPION_GRADE) {
		list = risen_taunts;
		length = G_N_ELEMENTS(risen_taunts);
	} else if (self->deed == LF_REVENANT_DEED_FLED) {
		list = fled_taunts;
		length = G_N_ELEMENTS(fled_taunts);
	} else {
		list = slew_taunts;
		length = G_N_ELEMENTS(slew_taunts);
	}
	words = fill(list[h % length], player);
	return g_strdup_printf("%s: \"%s\"", self->name, words);
}

gchar *
lf_revenant_make_plea(const LfRevenant *self)
{
	g_return_val_if_fail(self != NULL, NULL);

	if (!self->humanoid)
		return g_strdup_printf("%s sinks down before you, beaten, and watches you.", self->name);
	return g_strdup_printf("%s: \"%s\"", self->name, pleas[mix(self->seed, 0x91eau) % G_N_ELEMENTS(pleas)]);
}

LfItemTier
lf_revenant_trophy_tier(gint grade)
{
	if (grade <= 1)
		return LF_ITEM_TIER_UNCOMMON;
	if (grade == 2)
		return LF_ITEM_TIER_RARE;
	if (grade < LF_REVENANT_MAX_GRADE)
		return LF_ITEM_TIER_EPIC;
	return LF_ITEM_TIER_LEGENDARY;
}

gchar *
lf_revenant_make_trophy_name(
	const gchar *given,
	guint32      seed
){
	const gchar *who;
	gsize length;

	who = given != NULL && given[0] != '\0' ? given : "Revenant";
	length = strlen(who);
	/* "Varis' Grudge", "Grushnak's Grudge" */
	return g_strdup_printf("%s%s %s", who, length > 0 && who[length - 1] == 's' ? "'" : "'s",
	                       trophy_nouns[mix(seed, 0x7409u) % G_N_ELEMENTS(trophy_nouns)]);
}

guint64
lf_revenant_return_delay(
	guint32 seed,
	gint    grade
){
	guint32 h;

	h = mix(seed, 0xd0e0u + (guint32)grade);
	return LF_REVENANT_RETURN_MIN_SECONDS +
	       (guint64)h % (guint64)(LF_REVENANT_RETURN_MAX_SECONDS - LF_REVENANT_RETURN_MIN_SECONDS + 1);
}

gboolean
lf_revenant_is_lair_type(LfLocationType type)
{
	return type == LF_LOCATION_TYPE_DUNGEON_LABYRINTH || type == LF_LOCATION_TYPE_DUNGEON_KEEP ||
	       type == LF_LOCATION_TYPE_DUNGEON_RUIN || type == LF_LOCATION_TYPE_GRAVEYARD ||
	       type == LF_LOCATION_TYPE_COVEN;
}

gint
lf_revenant_pick_lair(
	const LfLocationSummary *locations,
	guint                    count,
	gint                     from_x,
	gint                     from_y,
	guint32                  seed
){
	gint best[3] = { -1, -1, -1 };
	gint64 dist[3] = { G_MAXINT64, G_MAXINT64, G_MAXINT64 };
	guint found;
	guint i;
	guint k;

	g_return_val_if_fail(locations != NULL || count == 0, -1);

	/* --- the three nearest claimable dungeons, nearest first --- */
	for (i = 0; i < count; i++) {
		gint64 dx;
		gint64 dy;
		gint64 d;

		if (!lf_revenant_is_lair_type(locations[i].location_type) ||
		    (locations[i].map_pixel_x == from_x && locations[i].map_pixel_y == from_y))
			continue;
		dx = (gint64)locations[i].map_pixel_x - from_x;
		dy = (gint64)locations[i].map_pixel_y - from_y;
		d = dx * dx + dy * dy;
		for (k = 0; k < 3; k++) {
			if (d < dist[k]) {
				guint m;

				for (m = 2; m > k; m--) {
					dist[m] = dist[m - 1];
					best[m] = best[m - 1];
				}
				dist[k] = d;
				best[k] = (gint)i;
				break;
			}
		}
	}
	found = 0;
	for (k = 0; k < 3; k++)
		if (best[k] >= 0)
			found++;
	if (found == 0)
		return -1;
	/* --- one of them, by the seed --- */
	return best[mix(seed, 0x1a12u) % found];
}

/* =========================================================================
 * G9: the later arc (habits, the weakness, the signature blow)
 * ========================================================================= */

LfRevenantHabit
lf_revenant_get_habit(const LfRevenant *self)
{
	g_return_val_if_fail(self != NULL, LF_REVENANT_HABIT_NONE);
	return self->habit;
}

LfRevenantHabit
lf_revenant_get_weakness(const LfRevenant *self)
{
	g_return_val_if_fail(self != NULL, LF_REVENANT_HABIT_MELEE);
	return (LfRevenantHabit)(LF_REVENANT_HABIT_MELEE + (gint)(mix(self->seed, 0xa11ce5u) % 3u));
}

gboolean
lf_revenant_is_weakness_known(const LfRevenant *self)
{
	g_return_val_if_fail(self != NULL, FALSE);
	return self->weakness_known;
}

LfRevenantHabit
lf_revenant_habit_for_source(LfDamageSource source)
{
	switch (source) {
	case LF_DAMAGE_SOURCE_MELEE:
	case LF_DAMAGE_SOURCE_HAND_TO_HAND:
		return LF_REVENANT_HABIT_MELEE;
	case LF_DAMAGE_SOURCE_RANGED:
		return LF_REVENANT_HABIT_RANGED;
	case LF_DAMAGE_SOURCE_SPELL:
		return LF_REVENANT_HABIT_MAGIC;
	case LF_DAMAGE_SOURCE_FALL:
	case LF_DAMAGE_SOURCE_ACTION:
	case LF_DAMAGE_SOURCE_POISON:
	case LF_DAMAGE_SOURCE_SCRIPT:
	case LF_DAMAGE_SOURCE_EXPOSURE:
	default:
		return LF_REVENANT_HABIT_NONE;
	}
}

LfRevenantHabit
lf_revenant_pick_habit(const guint *tallies)
{
	LfRevenantHabit best;
	gint habit;

	g_return_val_if_fail(tallies != NULL, LF_REVENANT_HABIT_NONE);

	best = LF_REVENANT_HABIT_NONE;
	for (habit = LF_REVENANT_HABIT_MELEE; habit < LF_REVENANT_N_HABITS; habit++)
		if (tallies[habit] > 0 && (best == LF_REVENANT_HABIT_NONE || tallies[habit] >= tallies[best]))
			best = (LfRevenantHabit)habit;
	return best;
}

gdouble
lf_revenant_blow_scale(
	const LfRevenant *self,
	LfRevenantHabit   habit
){
	gdouble scale;

	g_return_val_if_fail(self != NULL, 1.0);

	scale = 1.0;
	if (habit == LF_REVENANT_HABIT_NONE)
		return scale;
	if (habit == self->habit)
		scale *= LF_REVENANT_HABIT_SCALE;
	if (habit == lf_revenant_get_weakness(self))
		scale *= LF_REVENANT_WEAKNESS_SCALE;
	return scale;
}

gchar *
lf_revenant_make_signature(const LfRevenant *self)
{
	guint32 h;

	g_return_val_if_fail(self != NULL, NULL);

	h = mix(self->seed, 0x519u);
	if (self->humanoid)
		return g_strdup(person_signatures[h % G_N_ELEMENTS(person_signatures)]);
	return g_strdup(beast_signatures[h % G_N_ELEMENTS(beast_signatures)]);
}

gchar *
lf_revenant_make_arc_line(
	const LfRevenant *self,
	const gchar      *moment
){
	g_autofree gchar *signature = NULL;

	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(moment != NULL, NULL);

	if (g_strcmp0(moment, "habit") == 0) {
		if (self->humanoid)
			return g_strdup_printf("%s: \"Your %s again? I have learned them.\"", self->name,
			                       habit_words[CLAMP((gint)self->habit, 0, 3)]);
		return g_strdup_printf("%s shrugs off your %s: it has learned them.", self->name,
		                       habit_words[CLAMP((gint)self->habit, 0, 3)]);
	}
	if (g_strcmp0(moment, "weakness") == 0)
		return g_strdup_printf("%s reels: it cannot stand against %s.", self->name,
		                       habit_words[CLAMP((gint)lf_revenant_get_weakness(self), 0, 3)]);
	if (g_strcmp0(moment, "last-stand") == 0) {
		if (self->humanoid)
			return g_strdup_printf("%s: \"Not again. Not this time!\" It makes its last stand.", self->name);
		return g_strdup_printf("%s howls and makes its last stand.", self->name);
	}
	if (g_strcmp0(moment, "signature") == 0) {
		signature = lf_revenant_make_signature(self);
		return g_strdup_printf("%s strikes with its %s!", self->name, signature);
	}
	return NULL;
}
