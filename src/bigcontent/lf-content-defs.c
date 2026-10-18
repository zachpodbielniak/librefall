/*
 * lf-content-defs.c - the catalogue of big content
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.4.  The YAML reader of data/big-content.yaml: every
 * section is built into a staging catalogue and handed over only when
 * the whole document is valid, so a bad file adds nothing.  Mods
 * overlay their own big-content.yaml on the built-in one
 * (lf_content_catalogue_parse_overlay()): the documents are read in
 * order into one staging catalogue, an entry of a later document
 * replacing the earlier one of the same id.  See lf-content-defs.h and
 * docs/bigcontent/catalogue.org.
 */

#include "librefall.h"

#include <yaml-glib.h>
#include <math.h>
#include <string.h>

/* data/big-content.yaml as a C string (rules.mk) */
#include "lf-big-content-data.h"

G_DEFINE_ENUM_TYPE(LfContentEffectKind, lf_content_effect_kind,
	G_DEFINE_ENUM_VALUE(LF_CONTENT_EFFECT_ATTACK_DAMAGE, "attack-damage"),
	G_DEFINE_ENUM_VALUE(LF_CONTENT_EFFECT_TO_HIT, "to-hit"),
	G_DEFINE_ENUM_VALUE(LF_CONTENT_EFFECT_ARMOR, "armor"),
	G_DEFINE_ENUM_VALUE(LF_CONTENT_EFFECT_GOLD, "gold"),
	G_DEFINE_ENUM_VALUE(LF_CONTENT_EFFECT_PRICE, "price"),
	G_DEFINE_ENUM_VALUE(LF_CONTENT_EFFECT_MOVE_SPEED, "move-speed"),
	G_DEFINE_ENUM_VALUE(LF_CONTENT_EFFECT_SPELL_COST, "spell-cost"),
	G_DEFINE_ENUM_VALUE(LF_CONTENT_EFFECT_SPELL_MAGNITUDE, "spell-magnitude"))

struct _LfContentCatalogue {
	gint                 ref_count;
	GPtrArray           *super_dungeons;   /* LfSuperDungeonDef */
	GPtrArray           *elite_gates;      /* LfEliteGateDef */
	GPtrArray           *serpents;         /* LfSerpentDef */
	GPtrArray           *sigil_sets;       /* LfSigilSet */
	GPtrArray           *constellations;   /* LfFirmamentConstellation */
	GPtrArray           *nodes;            /* LfFirmamentNode */
	LfSharedQuestRules   shared;
	GPtrArray           *sources;          /* gchar *: the YAML documents, built-in first */
};

/* ------------------------------------------------------------------ */
/* Freeing                                                            */

static void
sigil_piece_free(gpointer data)
{
	LfSigilPiece *piece;

	piece = (LfSigilPiece *)data;
	g_free(piece->id);
	g_free(piece->name);
	g_free(piece->slot);
	g_free(piece);
}

static void
sigil_bonus_free(gpointer data)
{
	LfSigilBonus *bonus;

	bonus = (LfSigilBonus *)data;
	if (bonus->effects != NULL)
		g_array_unref(bonus->effects);
	g_free(bonus);
}

static void
sigil_set_free(gpointer data)
{
	LfSigilSet *set;

	set = (LfSigilSet *)data;
	g_free(set->id);
	g_free(set->name);
	g_free(set->text);
	if (set->pieces != NULL)
		g_ptr_array_unref(set->pieces);
	if (set->bonuses != NULL)
		g_ptr_array_unref(set->bonuses);
	g_free(set);
}

static void
node_free(gpointer data)
{
	LfFirmamentNode *node;

	node = (LfFirmamentNode *)data;
	g_free(node->id);
	g_free(node->name);
	g_free(node->constellation);
	if (node->requires != NULL)
		g_ptr_array_unref(node->requires);
	if (node->effects != NULL)
		g_array_unref(node->effects);
	g_free(node);
}

static void
constellation_free(gpointer data)
{
	LfFirmamentConstellation *constellation;

	constellation = (LfFirmamentConstellation *)data;
	g_free(constellation->id);
	g_free(constellation->name);
	g_free(constellation->text);
	g_free(constellation);
}

static void
wing_free(gpointer data)
{
	LfSuperWing *wing;

	wing = (LfSuperWing *)data;
	g_free(wing->name);
	g_free(wing->keeper_name);
	if (wing->roster != NULL)
		g_array_unref(wing->roster);
	g_free(wing);
}

static void
super_free(gpointer data)
{
	LfSuperDungeonDef *def;

	def = (LfSuperDungeonDef *)data;
	g_free(def->id);
	g_free(def->name);
	g_free(def->text);
	g_free(def->reward.sigil_set);
	if (def->wings != NULL)
		g_ptr_array_unref(def->wings);
	g_free(def);
}

static void
elite_free(gpointer data)
{
	LfEliteGateDef *def;

	def = (LfEliteGateDef *)data;
	g_free(def->id);
	g_free(def->name);
	g_free(def->text);
	g_free(def->reward.sigil_set);
	g_free(def);
}

static void
serpent_free(gpointer data)
{
	LfSerpentDef *def;

	def = (LfSerpentDef *)data;
	g_free(def->id);
	g_free(def->name);
	g_free(def->text);
	g_free(def->reward.sigil_set);
	g_free(def);
}

static LfContentCatalogue *
catalogue_new(void)
{
	LfContentCatalogue *self;

	self = g_new0(LfContentCatalogue, 1);
	self->ref_count = 1;
	self->super_dungeons = g_ptr_array_new_with_free_func(super_free);
	self->elite_gates = g_ptr_array_new_with_free_func(elite_free);
	self->serpents = g_ptr_array_new_with_free_func(serpent_free);
	self->sigil_sets = g_ptr_array_new_with_free_func(sigil_set_free);
	self->constellations = g_ptr_array_new_with_free_func(constellation_free);
	self->nodes = g_ptr_array_new_with_free_func(node_free);
	self->sources = g_ptr_array_new_with_free_func(g_free);
	/* the shared world quests' rules without a "shared-quests" section */
	self->shared.goal_factor = 3;
	self->shared.min_share = 1;
	self->shared.claim_cap = 4;
	self->shared.claim_seconds = 1.0;
	self->shared.gold_factor = 100;
	self->shared.renown = 2;
	self->shared.points_every = 5;
	return self;
}

LfContentCatalogue *
lf_content_catalogue_ref(LfContentCatalogue *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_content_catalogue_unref(LfContentCatalogue *self)
{
	if (self == NULL || !g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_ptr_array_unref(self->super_dungeons);
	g_ptr_array_unref(self->elite_gates);
	g_ptr_array_unref(self->serpents);
	g_ptr_array_unref(self->sigil_sets);
	g_ptr_array_unref(self->constellations);
	g_ptr_array_unref(self->nodes);
	g_ptr_array_unref(self->sources);
	g_free(self);
}

G_DEFINE_BOXED_TYPE(LfContentCatalogue, lf_content_catalogue, lf_content_catalogue_ref,
                    lf_content_catalogue_unref)

/* ------------------------------------------------------------------ */
/* The YAML reader                                                    */

static const gchar *
member_text(
	YamlMapping *map,
	const gchar *key
){
	YamlNode *node;

	if (!yaml_mapping_has_member(map, key))
		return NULL;
	node = yaml_mapping_get_member(map, key);
	if (node == NULL || yaml_node_get_node_type(node) != YAML_NODE_SCALAR)
		return NULL;
	return yaml_node_get_scalar(node);
}

static gboolean
parse_double(
	const gchar *text,
	gdouble     *out
){
	gdouble value;
	gchar *end;

	if (text == NULL || *text == '\0')
		return FALSE;
	value = g_ascii_strtod(text, &end);
	if (*end != '\0' || !isfinite(value))
		return FALSE;
	*out = value;
	return TRUE;
}

/* an integer member in [@min, @max] with a fallback; sets @error when
 * present but wrong or out of range */
static gboolean
member_int(
	YamlMapping  *map,
	const gchar  *key,
	gint          fallback,
	gint          min,
	gint          max,
	gint         *out,
	const gchar  *where,
	GError      **error
){
	const gchar *text;
	gdouble value;

	*out = fallback;
	if (!yaml_mapping_has_member(map, key))
		return TRUE;
	text = member_text(map, key);
	if (!parse_double(text, &value) || value != floor(value) || value < (gdouble)min ||
	    value > (gdouble)max) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: %s must be a whole number %d .. %d",
		            where, key, min, max);
		return FALSE;
	}
	*out = (gint)value;
	return TRUE;
}

static gboolean
member_double(
	YamlMapping  *map,
	const gchar  *key,
	gdouble       fallback,
	gdouble       min,
	gdouble       max,
	gdouble      *out,
	const gchar  *where,
	GError      **error
){
	const gchar *text;
	gdouble value;

	*out = fallback;
	if (!yaml_mapping_has_member(map, key))
		return TRUE;
	text = member_text(map, key);
	if (!parse_double(text, &value) || value < min || value > max) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: %s must be a number %g .. %g", where,
		            key, min, max);
		return FALSE;
	}
	*out = value;
	return TRUE;
}

/* a required non-empty text */
static gchar *
member_required(
	YamlMapping  *map,
	const gchar  *key,
	const gchar  *where,
	GError      **error
){
	const gchar *text;

	text = member_text(map, key);
	if (text == NULL || *text == '\0') {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s has no %s", where, key);
		return NULL;
	}
	return g_strdup(text);
}

/* an id: 1 .. 48 of letters, digits, '-' and '_' */
static gboolean
id_is_valid(const gchar *id)
{
	gsize i;
	gsize length;

	if (id == NULL)
		return FALSE;
	length = strlen(id);
	if (length == 0 || length > 48)
		return FALSE;
	for (i = 0; i < length; i++) {
		if (!g_ascii_isalnum(id[i]) && id[i] != '-' && id[i] != '_')
			return FALSE;
	}
	return TRUE;
}

/* a member that must be a sequence (absent: NULL, no error) */
static YamlSequence *
member_sequence(
	YamlMapping  *map,
	const gchar  *key,
	const gchar  *where,
	GError      **error
){
	YamlNode *node;

	if (!yaml_mapping_has_member(map, key))
		return NULL;
	node = yaml_mapping_get_member(map, key);
	if (node == NULL || yaml_node_get_node_type(node) == YAML_NODE_NULL)
		return NULL;
	if (yaml_node_get_node_type(node) != YAML_NODE_SEQUENCE) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: %s must be a list", where, key);
		return NULL;
	}
	return yaml_node_get_sequence(node);
}

/* the mapping of element @i of a list */
static YamlMapping *
element_mapping(
	YamlSequence  *list,
	guint          i,
	const gchar   *where,
	GError       **error
){
	YamlNode *element;

	element = yaml_sequence_get_element(list, i);
	if (element == NULL || yaml_node_get_node_type(element) != YAML_NODE_MAPPING) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: entry %u is not a mapping", where, i);
		return NULL;
	}
	return yaml_node_get_mapping(element);
}

/* a list of whole numbers */
static gboolean
member_numbers(
	YamlMapping  *map,
	const gchar  *key,
	gint          min,
	gint          max,
	GArray       *out,
	const gchar  *where,
	GError      **error
){
	YamlSequence *list;
	guint i;

	list = member_sequence(map, key, where, error);
	if (list == NULL)
		return error == NULL || *error == NULL;
	for (i = 0; i < yaml_sequence_get_length(list); i++) {
		YamlNode *element;
		gdouble value;
		gint number;

		element = yaml_sequence_get_element(list, i);
		if (element == NULL || yaml_node_get_node_type(element) != YAML_NODE_SCALAR ||
		    !parse_double(yaml_node_get_scalar(element), &value) || value != floor(value) ||
		    value < (gdouble)min || value > (gdouble)max) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: %s entry %u is not a whole number %d .. %d",
			            where, key, i, min, max);
			return FALSE;
		}
		number = (gint)value;
		g_array_append_val(out, number);
	}
	return TRUE;
}

/* a list of ids */
static gboolean
member_ids(
	YamlMapping  *map,
	const gchar  *key,
	GPtrArray    *out,
	const gchar  *where,
	GError      **error
){
	YamlSequence *list;
	guint i;

	list = member_sequence(map, key, where, error);
	if (list == NULL)
		return error == NULL || *error == NULL;
	for (i = 0; i < yaml_sequence_get_length(list); i++) {
		YamlNode *element;
		const gchar *text;

		element = yaml_sequence_get_element(list, i);
		text = element != NULL && yaml_node_get_node_type(element) == YAML_NODE_SCALAR
		       ? yaml_node_get_scalar(element) : NULL;
		if (!id_is_valid(text)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: %s entry %u is not an id", where, key, i);
			return FALSE;
		}
		g_ptr_array_add(out, g_strdup(text));
	}
	return TRUE;
}

/* effects: a list of { kind, amount } */
static GArray *
parse_effects(
	YamlMapping  *map,
	const gchar  *where,
	GError      **error
){
	g_autoptr(GArray) effects = NULL;
	YamlSequence *list;
	guint i;

	effects = g_array_new(FALSE, FALSE, sizeof(LfContentEffect));
	list = member_sequence(map, "effects", where, error);
	if (list == NULL) {
		if (error != NULL && *error != NULL)
			return NULL;
		return (GArray *)g_steal_pointer(&effects);
	}
	for (i = 0; i < yaml_sequence_get_length(list); i++) {
		YamlMapping *entry;
		LfContentEffect effect;
		const gchar *kind_text;
		gint kind;
		gint amount;

		entry = element_mapping(list, i, where, error);
		if (entry == NULL)
			return NULL;
		kind_text = member_text(entry, "kind");
		if (kind_text == NULL || !lf_enum_from_nick(LF_TYPE_CONTENT_EFFECT_KIND, kind_text, &kind)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: unknown effect kind \"%s\"", where,
			            kind_text != NULL ? kind_text : "");
			return NULL;
		}
		if (!member_int(entry, "amount", 0, -100, 1000, &amount, where, error))
			return NULL;
		if (amount == 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: an effect needs a non-zero amount", where);
			return NULL;
		}
		effect.kind = (LfContentEffectKind)kind;
		effect.amount = amount;
		g_array_append_val(effects, effect);
	}
	return (GArray *)g_steal_pointer(&effects);
}

/* a reward mapping (under "reward:"); the sigil set is checked once the
 * sets are all read */
static gboolean
parse_reward(
	YamlMapping      *map,
	LfContentReward  *out,
	const gchar      *where,
	GError          **error
){
	YamlNode *node;
	YamlMapping *reward;
	const gchar *tier_text;
	gint tier;
	gint points;

	memset(out, 0, sizeof(*out));
	out->tier = (gint)LF_ITEM_TIER_UNCOMMON;
	out->sigil_chance = 1000;
	node = yaml_mapping_has_member(map, "reward") ? yaml_mapping_get_member(map, "reward") : NULL;
	if (node == NULL || yaml_node_get_node_type(node) == YAML_NODE_NULL)
		return TRUE;
	if (yaml_node_get_node_type(node) != YAML_NODE_MAPPING) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: reward must be a mapping", where);
		return FALSE;
	}
	reward = yaml_node_get_mapping(node);
	if (!member_int(reward, "gold-per-level", 0, 0, 100000, &out->gold_per_level, where, error) ||
	    !member_int(reward, "sigil-chance", 1000, 0, 1000, &out->sigil_chance, where, error) ||
	    !member_int(reward, "points", 0, 0, 100, &points, where, error) ||
	    !member_int(reward, "renown", 0, 0, 1000, &out->renown, where, error))
		return FALSE;
	out->points = (guint)points;
	tier_text = member_text(reward, "tier");
	if (tier_text != NULL) {
		if (!lf_enum_from_nick(LF_TYPE_ITEM_TIER, tier_text, &tier) || tier < (gint)LF_ITEM_TIER_UNCOMMON ||
		    tier > (gint)LF_ITEM_TIER_LEGENDARY) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: unknown gear tier \"%s\"", where, tier_text);
			return FALSE;
		}
		out->tier = tier;
	}
	if (member_text(reward, "sigil-set") != NULL) {
		if (!id_is_valid(member_text(reward, "sigil-set"))) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: sigil-set is not an id", where);
			return FALSE;
		}
		out->sigil_set = g_strdup(member_text(reward, "sigil-set"));
	}
	return TRUE;
}

/* the group size range [min, max] of a mapping */
static gboolean
parse_group(
	YamlMapping  *map,
	guint        *out_min,
	guint        *out_max,
	guint         fallback_min,
	guint         fallback_max,
	const gchar  *where,
	GError      **error
){
	g_autoptr(GArray) group = NULL;

	*out_min = fallback_min;
	*out_max = fallback_max;
	if (!yaml_mapping_has_member(map, "group"))
		return TRUE;
	group = g_array_new(FALSE, FALSE, sizeof(gint));
	if (!member_numbers(map, "group", 1, LF_GROUP_SCALE_MAX_PARTY, group, where, error))
		return FALSE;
	if (group->len != 2 || g_array_index(group, gint, 0) > g_array_index(group, gint, 1)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: group must be [min, max] with min <= max", where);
		return FALSE;
	}
	*out_min = (guint)g_array_index(group, gint, 0);
	*out_max = (guint)g_array_index(group, gint, 1);
	return TRUE;
}

/* one wing */
static LfSuperWing *
parse_wing(
	YamlMapping  *map,
	const gchar  *where,
	GError      **error
){
	LfSuperWing *wing;
	gint blocks;
	gint extra;
	gint mobile;

	wing = g_new0(LfSuperWing, 1);
	wing->roster = g_array_new(FALSE, FALSE, sizeof(gint));
	wing->name = member_required(map, "name", where, error);
	wing->keeper_name = member_required(map, "keeper", where, error);
	if (wing->name == NULL || wing->keeper_name == NULL ||
	    !member_int(map, "blocks", 4, 2, 12, &blocks, where, error) ||
	    !member_int(map, "keeper-mobile", -1, 0, 255, &mobile, where, error) ||
	    !member_double(map, "keeper-health", 10.0, 1.0, 100.0, &wing->keeper_health, where, error) ||
	    !member_double(map, "keeper-damage", 1.5, 0.5, 10.0, &wing->keeper_damage, where, error) ||
	    !member_int(map, "foes-extra", 0, 0, 8, &extra, where, error) ||
	    !member_numbers(map, "roster", 0, 255, wing->roster, where, error)) {
		if (error != NULL && *error == NULL)
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s is not valid", where);
		wing_free(wing);
		return NULL;
	}
	if (mobile < 0 || wing->roster->len == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s needs a keeper-mobile and a non-empty roster",
		            where);
		wing_free(wing);
		return NULL;
	}
	wing->blocks = (guint)blocks;
	wing->keeper_mobile = mobile;
	wing->foes_extra = (guint)extra;
	return wing;
}

static gpointer
parse_super(
	YamlMapping  *map,
	guint         index,
	GError      **error
){
	g_autofree gchar *where = NULL;
	g_autofree gchar *where_id = NULL;
	LfSuperDungeonDef *def;
	YamlSequence *wings;
	g_autoptr(GArray) pixel = NULL;
	const gchar *id;
	gint level;
	gint lockout;
	gint points;
	guint i;

	id = member_text(map, "id");
	if (!id_is_valid(id)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "super dungeon %u has no valid id", index);
		return NULL;
	}
	where = g_strdup_printf("super dungeon \"%s\"", id);
	def = g_new0(LfSuperDungeonDef, 1);
	def->id = g_strdup(id);
	def->wings = g_ptr_array_new_with_free_func(wing_free);
	def->name = member_required(map, "name", where, error);
	def->text = g_strdup(member_text(map, "text") != NULL ? member_text(map, "text") : "");
	pixel = g_array_new(FALSE, FALSE, sizeof(gint));
	if (def->name == NULL ||
	    !member_numbers(map, "map", 0, LF_WORLD_MAP_WIDTH - 1, pixel, where, error) ||
	    !member_int(map, "min-level", 1, 1, 100, &level, where, error) ||
	    !member_int(map, "lockout-days", 7, 0, 365, &lockout, where, error) ||
	    !member_int(map, "wing-points", 1, 0, 100, &points, where, error) ||
	    !parse_group(map, &def->min_group, &def->max_group, 1, 5, where, error) ||
	    !parse_reward(map, &def->reward, where, error))
		goto fail;
	if (pixel->len != 2 || g_array_index(pixel, gint, 1) >= LF_WORLD_MAP_HEIGHT) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: map must be [x, y] on the %d x %d map", where,
		            LF_WORLD_MAP_WIDTH, LF_WORLD_MAP_HEIGHT);
		goto fail;
	}
	def->map_x = g_array_index(pixel, gint, 0);
	def->map_y = g_array_index(pixel, gint, 1);
	def->min_level = level;
	def->lockout_hours = (guint)lockout * 24;
	def->wing_points = (guint)points;

	wings = member_sequence(map, "wings", where, error);
	if (wings == NULL || yaml_sequence_get_length(wings) == 0 ||
	    yaml_sequence_get_length(wings) > LF_CONTENT_MAX_WINGS) {
		if (error != NULL && *error == NULL)
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s needs 1 .. %d wings", where,
			            LF_CONTENT_MAX_WINGS);
		goto fail;
	}
	for (i = 0; i < yaml_sequence_get_length(wings); i++) {
		YamlMapping *entry;
		LfSuperWing *wing;

		where_id = g_strdup_printf("%s wing %u", where, i + 1);
		entry = element_mapping(wings, i, where_id, error);
		if (entry == NULL)
			goto fail;
		wing = parse_wing(entry, where_id, error);
		if (wing == NULL)
			goto fail;
		g_ptr_array_add(def->wings, wing);
		g_clear_pointer(&where_id, g_free);
	}
	return def;

fail:
	super_free(def);
	return NULL;
}

static gpointer
parse_elite(
	YamlMapping  *map,
	guint         index,
	GError      **error
){
	g_autofree gchar *where = NULL;
	LfEliteGateDef *def;
	const gchar *id;
	gint level;
	gint closed;
	gint blocks;
	gint warden;
	g_autoptr(GArray) pixel = NULL;
	gint interval;
	gint lifetime;

	id = member_text(map, "id");
	if (!id_is_valid(id)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "elite gate %u has no valid id", index);
		return NULL;
	}
	where = g_strdup_printf("elite gate \"%s\"", id);
	def = g_new0(LfEliteGateDef, 1);
	def->id = g_strdup(id);
	def->name = member_required(map, "name", where, error);
	def->text = g_strdup(member_text(map, "text") != NULL ? member_text(map, "text") : "");
	if (def->name == NULL ||
	    !member_int(map, "min-level", 1, 1, 100, &level, where, error) ||
	    !member_int(map, "closed-gates", 0, 0, 1000, &closed, where, error) ||
	    !member_int(map, "blocks", 6, 2, 12, &blocks, where, error) ||
	    !member_double(map, "health", 2.0, 1.0, 10.0, &def->health, where, error) ||
	    !member_double(map, "damage", 1.4, 1.0, 5.0, &def->damage, where, error) ||
	    !member_int(map, "warden-mobile", 31, 0, 255, &warden, where, error) ||
	    !member_int(map, "interval-hours", 96, 1, 24 * 365, &interval, where, error) ||
	    !member_int(map, "chance", 400, 0, 1000, &def->chance, where, error) ||
	    !member_int(map, "lifetime-hours", 36, 1, 24 * 60, &lifetime, where, error) ||
	    !parse_group(map, &def->min_group, &def->max_group, 1, 5, where, error) ||
	    !parse_reward(map, &def->reward, where, error)) {
		elite_free(def);
		return NULL;
	}
	/* the pixel of the location its plane belongs to (the realm's gate):
	 * a dungeon's pixel of the classic map, so the realm can plan its
	 * plane from real blocks; without "map", the one by Daggerfall */
	def->map_x = 206;
	def->map_y = 210;
	if (yaml_mapping_has_member(map, "map")) {
		pixel = g_array_new(FALSE, FALSE, sizeof(gint));
		if (!member_numbers(map, "map", 0, LF_WORLD_MAP_WIDTH - 1, pixel, where, error)) {
			elite_free(def);
			return NULL;
		}
		if (pixel->len != 2 || g_array_index(pixel, gint, 1) >= LF_WORLD_MAP_HEIGHT) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: map must be [x, y] on the %d x %d map", where,
			            LF_WORLD_MAP_WIDTH, LF_WORLD_MAP_HEIGHT);
			elite_free(def);
			return NULL;
		}
		def->map_x = g_array_index(pixel, gint, 0);
		def->map_y = g_array_index(pixel, gint, 1);
	}
	def->min_level = level;
	def->closed_gates = (guint)closed;
	def->blocks = (guint)blocks;
	def->warden_mobile = warden;
	def->interval_hours = (guint)interval;
	def->lifetime_hours = (guint)lifetime;
	return def;
}

static gpointer
parse_serpent(
	YamlMapping  *map,
	guint         index,
	GError      **error
){
	g_autofree gchar *where = NULL;
	LfSerpentDef *def;
	const gchar *id;
	gint health;
	gint hull;
	gint interval;
	gint minutes;

	id = member_text(map, "id");
	if (!id_is_valid(id)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "sea serpent %u has no valid id", index);
		return NULL;
	}
	where = g_strdup_printf("sea serpent \"%s\"", id);
	def = g_new0(LfSerpentDef, 1);
	def->id = g_strdup(id);
	def->name = member_required(map, "name", where, error);
	def->text = g_strdup(member_text(map, "text") != NULL ? member_text(map, "text") : "");
	if (def->name == NULL ||
	    !member_int(map, "health", 3000, 10, 10000000, &health, where, error) ||
	    !member_int(map, "strike-hull", 30, 1, 100000, &hull, where, error) ||
	    !member_double(map, "strike-seconds", 6.0, 0.5, 600.0, &def->strike_seconds, where, error) ||
	    !member_double(map, "reach", 80.0, 5.0, 2000.0, &def->reach, where, error) ||
	    !member_int(map, "interval-hours", 120, 1, 24 * 365, &interval, where, error) ||
	    !member_int(map, "chance", 350, 0, 1000, &def->chance, where, error) ||
	    !member_int(map, "lifetime-minutes", 45, 1, 24 * 60, &minutes, where, error) ||
	    !parse_group(map, &def->min_group, &def->min_group, 1, 1, where, error) ||
	    !parse_reward(map, &def->reward, where, error)) {
		serpent_free(def);
		return NULL;
	}
	def->health = (guint)health;
	def->strike_hull = (guint)hull;
	def->interval_hours = (guint)interval;
	def->lifetime_minutes = (guint)minutes;
	return def;
}

static gpointer
parse_set(
	YamlMapping  *map,
	guint         index,
	GError      **error
){
	g_autofree gchar *where = NULL;
	LfSigilSet *set;
	YamlSequence *pieces;
	YamlSequence *bonuses;
	const gchar *id;
	guint i;

	id = member_text(map, "id");
	if (!id_is_valid(id)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "sigil set %u has no valid id", index);
		return NULL;
	}
	where = g_strdup_printf("sigil set \"%s\"", id);
	set = g_new0(LfSigilSet, 1);
	set->id = g_strdup(id);
	set->pieces = g_ptr_array_new_with_free_func(sigil_piece_free);
	set->bonuses = g_ptr_array_new_with_free_func(sigil_bonus_free);
	set->name = member_required(map, "name", where, error);
	set->text = g_strdup(member_text(map, "text") != NULL ? member_text(map, "text") : "");
	if (set->name == NULL)
		goto fail;

	/* the pieces: at most one a slot, at least two */
	pieces = member_sequence(map, "pieces", where, error);
	if (pieces == NULL || yaml_sequence_get_length(pieces) < 2 || yaml_sequence_get_length(pieces) > 8) {
		if (error != NULL && *error == NULL)
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s needs 2 .. 8 pieces", where);
		goto fail;
	}
	for (i = 0; i < yaml_sequence_get_length(pieces); i++) {
		YamlMapping *entry;
		LfSigilPiece *piece;
		guint j;

		entry = element_mapping(pieces, i, where, error);
		if (entry == NULL)
			goto fail;
		piece = g_new0(LfSigilPiece, 1);
		g_ptr_array_add(set->pieces, piece);
		piece->id = g_strdup(member_text(entry, "id"));
		piece->name = g_strdup(member_text(entry, "name"));
		piece->slot = g_strdup(member_text(entry, "slot"));
		if (!id_is_valid(piece->id) || piece->name == NULL || *piece->name == '\0' ||
		    !id_is_valid(piece->slot)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: piece %u needs an id, a name and a slot",
			            where, i);
			goto fail;
		}
		for (j = 0; j < i; j++) {
			const LfSigilPiece *other;

			other = (const LfSigilPiece *)g_ptr_array_index(set->pieces, j);
			if (g_strcmp0(other->slot, piece->slot) == 0 || g_strcmp0(other->id, piece->id) == 0) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: piece \"%s\" repeats an id or a slot",
				            where, piece->id);
				goto fail;
			}
		}
	}

	/* the bonuses, by pieces needed (1 .. the pieces, ascending, each once) */
	bonuses = member_sequence(map, "bonuses", where, error);
	if (bonuses == NULL || yaml_sequence_get_length(bonuses) == 0) {
		if (error != NULL && *error == NULL)
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s has no bonuses", where);
		goto fail;
	}
	for (i = 0; i < yaml_sequence_get_length(bonuses); i++) {
		YamlMapping *entry;
		LfSigilBonus *bonus;
		gint needed;

		entry = element_mapping(bonuses, i, where, error);
		if (entry == NULL)
			goto fail;
		if (!member_int(entry, "pieces", 0, 1, 8, &needed, where, error))
			goto fail;
		if (needed < 2 || (guint)needed > set->pieces->len) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: a bonus needs 2 .. %u pieces (it names %d)", where, set->pieces->len, needed);
			goto fail;
		}
		if (set->bonuses->len > 0 &&
		    ((const LfSigilBonus *)g_ptr_array_index(set->bonuses, set->bonuses->len - 1))->pieces >= (guint)needed) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: bonuses must ask for more pieces each", where);
			goto fail;
		}
		bonus = g_new0(LfSigilBonus, 1);
		g_ptr_array_add(set->bonuses, bonus);
		bonus->pieces = (guint)needed;
		bonus->effects = parse_effects(entry, where, error);
		if (bonus->effects == NULL)
			goto fail;
		if (bonus->effects->len == 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: a bonus of %d pieces has no effects", where,
			            needed);
			goto fail;
		}
	}
	return set;

fail:
	sigil_set_free(set);
	return NULL;
}

static gboolean
parse_firmament(
	YamlMapping         *root,
	LfContentCatalogue  *staging,
	GError             **error
){
	YamlNode *node;
	YamlMapping *map;
	YamlSequence *constellations;
	g_autoptr(GHashTable) seen_constellations = NULL;
	g_autoptr(GHashTable) seen_nodes = NULL;
	guint i;
	guint j;

	/* ids of this document: twice in it is an error; an earlier document's
	 * constellation (with its stars) or star is replaced */
	seen_constellations = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	seen_nodes = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	node = yaml_mapping_has_member(root, "firmament") ? yaml_mapping_get_member(root, "firmament") : NULL;
	if (node == NULL || yaml_node_get_node_type(node) == YAML_NODE_NULL)
		return TRUE;
	if (yaml_node_get_node_type(node) != YAML_NODE_MAPPING) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "firmament must be a mapping");
		return FALSE;
	}
	map = yaml_node_get_mapping(node);
	constellations = member_sequence(map, "constellations", "firmament", error);
	if (constellations == NULL)
		return error == NULL || *error == NULL;
	for (i = 0; i < yaml_sequence_get_length(constellations); i++) {
		g_autofree gchar *where = NULL;
		YamlMapping *entry;
		LfFirmamentConstellation *constellation;
		YamlSequence *stars;
		const gchar *id;

		entry = element_mapping(constellations, i, "firmament constellations", error);
		if (entry == NULL)
			return FALSE;
		id = member_text(entry, "id");
		if (!id_is_valid(id)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "constellation %u has no valid id", i);
			return FALSE;
		}
		where = g_strdup_printf("constellation \"%s\"", id);
		if (g_hash_table_contains(seen_constellations, id)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s is listed twice", where);
			return FALSE;
		}
		g_hash_table_add(seen_constellations, g_strdup(id));
		/* an earlier document's constellation goes, its stars with it */
		for (j = staging->constellations->len; j > 0; j--) {
			if (g_strcmp0(((LfFirmamentConstellation *)g_ptr_array_index(staging->constellations, j - 1))->id,
			              id) == 0)
				g_ptr_array_remove_index(staging->constellations, j - 1);
		}
		for (j = staging->nodes->len; j > 0; j--) {
			if (g_strcmp0(((LfFirmamentNode *)g_ptr_array_index(staging->nodes, j - 1))->constellation, id) == 0)
				g_ptr_array_remove_index(staging->nodes, j - 1);
		}
		constellation = g_new0(LfFirmamentConstellation, 1);
		g_ptr_array_add(staging->constellations, constellation);
		constellation->id = g_strdup(id);
		constellation->name = member_required(entry, "name", where, error);
		constellation->text = g_strdup(member_text(entry, "text") != NULL ? member_text(entry, "text") : "");
		if (constellation->name == NULL)
			return FALSE;

		stars = member_sequence(entry, "nodes", where, error);
		if (stars == NULL || yaml_sequence_get_length(stars) == 0) {
			if (error != NULL && *error == NULL)
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s has no nodes", where);
			return FALSE;
		}
		for (j = 0; j < yaml_sequence_get_length(stars); j++) {
			g_autofree gchar *star_where = NULL;
			YamlMapping *star;
			LfFirmamentNode *nd;
			const gchar *star_id;
			gint cost;
			guint k;

			star = element_mapping(stars, j, where, error);
			if (star == NULL)
				return FALSE;
			star_id = member_text(star, "id");
			if (!id_is_valid(star_id)) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: node %u has no valid id", where, j);
				return FALSE;
			}
			star_where = g_strdup_printf("firmament node \"%s\"", star_id);
			if (g_hash_table_contains(seen_nodes, star_id)) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s is listed twice", star_where);
				return FALSE;
			}
			g_hash_table_add(seen_nodes, g_strdup(star_id));
			/* the same star of an earlier document under another constellation moves here */
			for (k = staging->nodes->len; k > 0; k--) {
				if (g_strcmp0(((LfFirmamentNode *)g_ptr_array_index(staging->nodes, k - 1))->id, star_id) == 0)
					g_ptr_array_remove_index(staging->nodes, k - 1);
			}
			nd = g_new0(LfFirmamentNode, 1);
			g_ptr_array_add(staging->nodes, nd);
			nd->id = g_strdup(star_id);
			nd->constellation = g_strdup(id);
			nd->requires = g_ptr_array_new_with_free_func(g_free);
			nd->name = member_required(star, "name", star_where, error);
			if (nd->name == NULL || !member_int(star, "cost", 1, 1, 20, &cost, star_where, error) ||
			    !member_ids(star, "requires", nd->requires, star_where, error))
				return FALSE;
			nd->cost = (guint)cost;
			nd->effects = parse_effects(star, star_where, error);
			if (nd->effects == NULL)
				return FALSE;
			if (nd->effects->len == 0) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s has no effects", star_where);
				return FALSE;
			}
		}
	}

	/* every requirement names a known node other than itself, and the
	 * requirements are no cycle: walk each node's chain (at most the
	 * number of nodes deep) */
	for (i = 0; i < staging->nodes->len; i++) {
		const LfFirmamentNode *nd;

		nd = (const LfFirmamentNode *)g_ptr_array_index(staging->nodes, i);
		for (j = 0; j < nd->requires->len; j++) {
			const gchar *req;
			const LfFirmamentNode *found;
			guint k;

			req = (const gchar *)g_ptr_array_index(nd->requires, j);
			found = NULL;
			for (k = 0; k < staging->nodes->len; k++) {
				if (g_strcmp0(((const LfFirmamentNode *)g_ptr_array_index(staging->nodes, k))->id, req) == 0)
					found = (const LfFirmamentNode *)g_ptr_array_index(staging->nodes, k);
			}
			if (found == NULL || found == nd) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "firmament node \"%s\" requires \"%s\", which is %s", nd->id, req,
				            found == NULL ? "unknown" : "itself");
				return FALSE;
			}
		}
	}
	for (i = 0; i < staging->nodes->len; i++) {
		const LfFirmamentNode *start;
		GPtrArray *frontier;
		guint steps;

		/* breadth first from the node over its requirements: reaching
		 * the node again is a cycle; more levels than nodes cannot be */
		start = (const LfFirmamentNode *)g_ptr_array_index(staging->nodes, i);
		frontier = g_ptr_array_new();
		g_ptr_array_add(frontier, (gpointer)start);
		for (steps = 0; steps <= staging->nodes->len && frontier->len > 0; steps++) {
			GPtrArray *next;
			guint a;

			next = g_ptr_array_new();
			for (a = 0; a < frontier->len; a++) {
				const LfFirmamentNode *current;
				guint b;

				current = (const LfFirmamentNode *)g_ptr_array_index(frontier, a);
				for (b = 0; b < current->requires->len; b++) {
					const LfFirmamentNode *req;
					guint k;

					req = NULL;
					for (k = 0; k < staging->nodes->len; k++) {
						if (g_strcmp0(((const LfFirmamentNode *)g_ptr_array_index(staging->nodes, k))->id,
						              (const gchar *)g_ptr_array_index(current->requires, b)) == 0)
							req = (const LfFirmamentNode *)g_ptr_array_index(staging->nodes, k);
					}
					if (req == start) {
						g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
						            "firmament node \"%s\" requires itself through a cycle", start->id);
						g_ptr_array_unref(next);
						g_ptr_array_unref(frontier);
						return FALSE;
					}
					if (req != NULL)
						g_ptr_array_add(next, (gpointer)req);
				}
			}
			g_ptr_array_unref(frontier);
			frontier = next;
		}
		g_ptr_array_unref(frontier);
	}
	return TRUE;
}

static gboolean
parse_shared(
	YamlMapping         *root,
	LfSharedQuestRules  *rules,
	GError             **error
){
	YamlNode *node;
	YamlMapping *map;
	gint goal;
	gint share;
	gint cap;
	gint points;
	gdouble seconds;

	node = yaml_mapping_has_member(root, "shared-quests") ? yaml_mapping_get_member(root, "shared-quests") : NULL;
	if (node == NULL || yaml_node_get_node_type(node) == YAML_NODE_NULL)
		return TRUE;
	if (yaml_node_get_node_type(node) != YAML_NODE_MAPPING) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "shared-quests must be a mapping");
		return FALSE;
	}
	map = yaml_node_get_mapping(node);
	if (!member_int(map, "goal-factor", (gint)rules->goal_factor, 1, 1000, &goal, "shared-quests", error) ||
	    !member_int(map, "min-share", (gint)rules->min_share, 1, 1000, &share, "shared-quests", error) ||
	    !member_int(map, "claim-cap", (gint)rules->claim_cap, 1, 64, &cap, "shared-quests", error) ||
	    !member_double(map, "claim-seconds", rules->claim_seconds, 0.0, 600.0, &seconds, "shared-quests", error) ||
	    !member_int(map, "gold-factor", rules->gold_factor, 0, 1000, &rules->gold_factor, "shared-quests", error) ||
	    !member_int(map, "renown", rules->renown, 0, 1000, &rules->renown, "shared-quests", error) ||
	    !member_int(map, "points-every", (gint)rules->points_every, 0, 1000, &points, "shared-quests", error))
		return FALSE;
	rules->goal_factor = (guint)goal;
	rules->min_share = (guint)share;
	rules->claim_cap = (guint)cap;
	rules->claim_seconds = seconds;
	rules->points_every = (guint)points;
	return TRUE;
}

/* the reward sets must exist */
static gboolean
check_reward_set(
	LfContentCatalogue  *staging,
	const LfContentReward *reward,
	const gchar         *owner,
	GError             **error
){
	if (reward->sigil_set != NULL && lf_content_catalogue_find_sigil_set(staging, reward->sigil_set) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s drops sigils of an unknown set \"%s\"", owner,
		            reward->sigil_set);
		return FALSE;
	}
	return TRUE;
}

/* a list of entries of one kind, each parsed with @parse and its id
 * checked against the earlier ones: twice in one document is an error,
 * an id an earlier document (the built-in catalogue, a lower mod) listed
 * is replaced where it stood */
typedef gpointer (*EntryParser) (YamlMapping *map, guint index, GError **error);

static gboolean
parse_list(
	YamlMapping   *root,
	const gchar   *key,
	EntryParser    parse,
	GPtrArray     *out,
	GError       **error
){
	g_autoptr(GHashTable) seen = NULL;
	YamlSequence *list;
	guint i;
	guint j;

	list = member_sequence(root, key, key, error);
	if (list == NULL)
		return error == NULL || *error == NULL;
	for (i = 0; i < yaml_sequence_get_length(list); i++) {
		YamlMapping *entry;
		gpointer parsed;
		const gchar *id;

		entry = element_mapping(list, i, key, error);
		if (entry == NULL)
			return FALSE;
		id = member_text(entry, "id");
		parsed = parse(entry, i, error);
		if (parsed == NULL)
			return FALSE;
		if (seen == NULL)
			seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
		if (g_hash_table_contains(seen, id)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: \"%s\" is listed twice", key, id);
			/* the entry is not yet owned by the array */
			g_ptr_array_add(out, parsed);
			return FALSE;
		}
		g_hash_table_add(seen, g_strdup(id));
		/* every entry starts with its id (a char pointer): an earlier document's is replaced in place */
		for (j = 0; j < out->len; j++) {
			if (g_strcmp0(*(const gchar **)g_ptr_array_index(out, j), id) == 0)
				break;
		}
		if (j < out->len) {
			g_ptr_array_remove_index(out, j);
			g_ptr_array_insert(out, (gint)j, parsed);
		} else {
			g_ptr_array_add(out, parsed);
		}
	}
	return TRUE;
}

/* one document read into @staging: its version, then every section; a
 * later document's entries replace the earlier ones of the same id */
static gboolean
parse_document(
	LfContentCatalogue  *staging,
	const gchar         *text,
	gssize               length,
	GError             **error
){
	g_autoptr(YamlParser) parser = NULL;
	g_autoptr(GError) local = NULL;
	YamlNode *root_node;
	YamlMapping *root;
	gint version;

	parser = yaml_parser_new();
	if (!yaml_parser_load_from_data(parser, text, length, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "big content catalogue: %s", local->message);
		return FALSE;
	}
	root_node = yaml_parser_get_root(parser);
	if (root_node == NULL || yaml_node_get_node_type(root_node) != YAML_NODE_MAPPING) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "big content catalogue: expected a mapping");
		return FALSE;
	}
	root = yaml_node_get_mapping(root_node);
	if (!member_int(root, "version", 1, -1000, 1000, &version, "big content catalogue", error))
		return FALSE;
	if (version != 1) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "big content catalogue: version %d is not 1", version);
		return FALSE;
	}
	return parse_list(root, "sigil-sets", parse_set, staging->sigil_sets, error) &&
	       parse_list(root, "super-dungeons", parse_super, staging->super_dungeons, error) &&
	       parse_list(root, "elite-gates", parse_elite, staging->elite_gates, error) &&
	       parse_list(root, "sea-serpents", parse_serpent, staging->serpents, error) &&
	       parse_firmament(root, staging, error) &&
	       parse_shared(root, &staging->shared, error);
}

/* what holds only for the documents together: the reward sets exist and
 * no two sets share a piece id */
static gboolean
check_catalogue(
	LfContentCatalogue  *staging,
	GError             **error
){
	g_autoptr(GHashTable) pieces = NULL;
	guint i;
	guint j;

	for (i = 0; i < staging->super_dungeons->len; i++) {
		const LfSuperDungeonDef *def;

		def = (const LfSuperDungeonDef *)g_ptr_array_index(staging->super_dungeons, i);
		if (!check_reward_set(staging, &def->reward, def->id, error))
			return FALSE;
	}
	for (i = 0; i < staging->elite_gates->len; i++) {
		const LfEliteGateDef *def;

		def = (const LfEliteGateDef *)g_ptr_array_index(staging->elite_gates, i);
		if (!check_reward_set(staging, &def->reward, def->id, error))
			return FALSE;
	}
	for (i = 0; i < staging->serpents->len; i++) {
		const LfSerpentDef *def;

		def = (const LfSerpentDef *)g_ptr_array_index(staging->serpents, i);
		if (!check_reward_set(staging, &def->reward, def->id, error))
			return FALSE;
	}
	pieces = g_hash_table_new(g_str_hash, g_str_equal);
	for (i = 0; i < staging->sigil_sets->len; i++) {
		const LfSigilSet *set;

		set = (const LfSigilSet *)g_ptr_array_index(staging->sigil_sets, i);
		for (j = 0; j < set->pieces->len; j++) {
			const LfSigilPiece *piece;

			piece = (const LfSigilPiece *)g_ptr_array_index(set->pieces, j);
			if (g_hash_table_contains(pieces, piece->id)) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "the sigil \"%s\" of the set \"%s\" is a piece of another set too", piece->id,
				            set->id);
				return FALSE;
			}
			g_hash_table_add(pieces, piece->id);
		}
	}
	return TRUE;
}

/* the documents in order into one staging catalogue; NULL and @error when one fails */
static LfContentCatalogue *
parse_documents(
	GPtrArray    *texts,
	GError      **error
){
	g_autoptr(GError) failure = NULL;
	LfContentCatalogue *staging;
	guint i;

	staging = catalogue_new();
	for (i = 0; i < texts->len; i++) {
		if (!parse_document(staging, (const gchar *)g_ptr_array_index(texts, i), -1, &failure)) {
			if (i > 0)
				g_prefix_error(&failure, "overlay %u: ", i);
			goto fail;
		}
		g_ptr_array_add(staging->sources, g_strdup((const gchar *)g_ptr_array_index(texts, i)));
	}
	if (!check_catalogue(staging, &failure))
		goto fail;
	return staging;

fail:
	g_propagate_error(error, g_steal_pointer(&failure));
	lf_content_catalogue_unref(staging);
	return NULL;
}

LfContentCatalogue *
lf_content_catalogue_parse(
	const gchar  *text,
	gssize        length,
	GError      **error
){
	g_autoptr(GPtrArray) texts = NULL;

	g_return_val_if_fail(text != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	/* everything is read into the staging catalogue; any failure frees it */
	texts = g_ptr_array_new_with_free_func(g_free);
	g_ptr_array_add(texts, length < 0 ? g_strdup(text) : g_strndup(text, (gsize)length));
	return parse_documents(texts, error);
}

LfContentCatalogue *
lf_content_catalogue_parse_overlay(
	LfContentCatalogue  *base,
	const gchar         *text,
	gssize               length,
	GError             **error
){
	g_autoptr(GPtrArray) texts = NULL;
	guint i;

	g_return_val_if_fail(base != NULL, NULL);
	g_return_val_if_fail(text != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	/* the base's own documents again, then the overlay: nothing of the base is shared */
	texts = g_ptr_array_new_with_free_func(g_free);
	for (i = 0; i < base->sources->len; i++)
		g_ptr_array_add(texts, g_strdup((const gchar *)g_ptr_array_index(base->sources, i)));
	g_ptr_array_add(texts, length < 0 ? g_strdup(text) : g_strndup(text, (gsize)length));
	return parse_documents(texts, error);
}

LfContentCatalogue *
lf_content_catalogue_parse_overlay_files(
	LfContentCatalogue   *base,
	const gchar * const  *paths,
	GError              **error
){
	LfContentCatalogue *current;
	guint i;

	g_return_val_if_fail(base != NULL, NULL);
	g_return_val_if_fail(paths != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	current = lf_content_catalogue_ref(base);
	for (i = 0; paths[i] != NULL; i++) {
		g_autofree gchar *text = NULL;
		g_autoptr(GError) local = NULL;
		LfContentCatalogue *next;
		gsize length;

		if (!g_file_get_contents(paths[i], &text, &length, &local)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "big content overlay %s: %s", paths[i],
			            local->message);
			lf_content_catalogue_unref(current);
			return NULL;
		}
		next = lf_content_catalogue_parse_overlay(current, text, (gssize)length, &local);
		lf_content_catalogue_unref(current);
		if (next == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "big content overlay %s: %s", paths[i],
			            local->message);
			return NULL;
		}
		current = next;
	}
	return current;
}

guint
lf_content_catalogue_get_document_count(LfContentCatalogue *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->sources->len;
}

const gchar *
lf_content_catalogue_builtin_text(void)
{
	return lf_big_content_catalogue;
}

LfContentCatalogue *
lf_content_catalogue_get_builtin(void)
{
	static LfContentCatalogue *builtin = NULL;

	if (g_once_init_enter(&builtin)) {
		g_autoptr(GError) error = NULL;
		LfContentCatalogue *parsed;

		parsed = lf_content_catalogue_parse(lf_big_content_catalogue, -1, &error);
		if (parsed == NULL)
			g_error("the built-in big content catalogue is invalid: %s", error->message);
		g_once_init_leave(&builtin, parsed);
	}
	return builtin;
}

/* ------------------------------------------------------------------ */
/* Lookups                                                            */

static gconstpointer
entry_at(
	GPtrArray *list,
	guint      index
){
	return index < list->len ? g_ptr_array_index(list, index) : NULL;
}

/* the entry whose first member, an id, is @id */
static gconstpointer
entry_find(
	GPtrArray    *list,
	const gchar  *id
){
	guint i;

	if (id == NULL)
		return NULL;
	for (i = 0; i < list->len; i++) {
		if (g_strcmp0(*(const gchar **)g_ptr_array_index(list, i), id) == 0)
			return g_ptr_array_index(list, i);
	}
	return NULL;
}

guint
lf_content_catalogue_get_super_dungeon_count(LfContentCatalogue *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->super_dungeons->len;
}

const LfSuperDungeonDef *
lf_content_catalogue_get_super_dungeon(
	LfContentCatalogue *self,
	guint               index
){
	g_return_val_if_fail(self != NULL, NULL);
	return (const LfSuperDungeonDef *)entry_at(self->super_dungeons, index);
}

const LfSuperDungeonDef *
lf_content_catalogue_find_super_dungeon(
	LfContentCatalogue *self,
	const gchar        *id
){
	g_return_val_if_fail(self != NULL, NULL);
	return (const LfSuperDungeonDef *)entry_find(self->super_dungeons, id);
}

guint
lf_content_catalogue_get_elite_gate_count(LfContentCatalogue *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->elite_gates->len;
}

const LfEliteGateDef *
lf_content_catalogue_get_elite_gate(
	LfContentCatalogue *self,
	guint               index
){
	g_return_val_if_fail(self != NULL, NULL);
	return (const LfEliteGateDef *)entry_at(self->elite_gates, index);
}

const LfEliteGateDef *
lf_content_catalogue_find_elite_gate(
	LfContentCatalogue *self,
	const gchar        *id
){
	g_return_val_if_fail(self != NULL, NULL);
	return (const LfEliteGateDef *)entry_find(self->elite_gates, id);
}

guint
lf_content_catalogue_get_serpent_count(LfContentCatalogue *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->serpents->len;
}

const LfSerpentDef *
lf_content_catalogue_get_serpent(
	LfContentCatalogue *self,
	guint               index
){
	g_return_val_if_fail(self != NULL, NULL);
	return (const LfSerpentDef *)entry_at(self->serpents, index);
}

const LfSerpentDef *
lf_content_catalogue_find_serpent(
	LfContentCatalogue *self,
	const gchar        *id
){
	g_return_val_if_fail(self != NULL, NULL);
	return (const LfSerpentDef *)entry_find(self->serpents, id);
}

guint
lf_content_catalogue_get_sigil_set_count(LfContentCatalogue *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->sigil_sets->len;
}

const LfSigilSet *
lf_content_catalogue_get_sigil_set(
	LfContentCatalogue *self,
	guint               index
){
	g_return_val_if_fail(self != NULL, NULL);
	return (const LfSigilSet *)entry_at(self->sigil_sets, index);
}

const LfSigilSet *
lf_content_catalogue_find_sigil_set(
	LfContentCatalogue *self,
	const gchar        *id
){
	g_return_val_if_fail(self != NULL, NULL);
	return (const LfSigilSet *)entry_find(self->sigil_sets, id);
}

const LfSigilPiece *
lf_content_catalogue_find_sigil_piece(
	LfContentCatalogue  *self,
	const gchar         *piece_id,
	const LfSigilSet   **out_set
){
	guint i;
	guint j;

	g_return_val_if_fail(self != NULL, NULL);

	if (piece_id == NULL)
		return NULL;
	for (i = 0; i < self->sigil_sets->len; i++) {
		const LfSigilSet *set;

		set = (const LfSigilSet *)g_ptr_array_index(self->sigil_sets, i);
		for (j = 0; j < set->pieces->len; j++) {
			const LfSigilPiece *piece;

			piece = (const LfSigilPiece *)g_ptr_array_index(set->pieces, j);
			if (g_strcmp0(piece->id, piece_id) == 0) {
				if (out_set != NULL)
					*out_set = set;
				return piece;
			}
		}
	}
	return NULL;
}

guint
lf_content_catalogue_get_constellation_count(LfContentCatalogue *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->constellations->len;
}

const LfFirmamentConstellation *
lf_content_catalogue_get_constellation(
	LfContentCatalogue *self,
	guint               index
){
	g_return_val_if_fail(self != NULL, NULL);
	return (const LfFirmamentConstellation *)entry_at(self->constellations, index);
}

guint
lf_content_catalogue_get_node_count(LfContentCatalogue *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->nodes->len;
}

const LfFirmamentNode *
lf_content_catalogue_get_node(
	LfContentCatalogue *self,
	guint               index
){
	g_return_val_if_fail(self != NULL, NULL);
	return (const LfFirmamentNode *)entry_at(self->nodes, index);
}

const LfFirmamentNode *
lf_content_catalogue_find_node(
	LfContentCatalogue *self,
	const gchar        *id
){
	g_return_val_if_fail(self != NULL, NULL);
	return (const LfFirmamentNode *)entry_find(self->nodes, id);
}

const LfSharedQuestRules *
lf_content_catalogue_get_shared_rules(LfContentCatalogue *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return &self->shared;
}

gchar *
lf_content_effect_describe(const LfContentEffect *effect)
{
	const gchar *nick;
	const gchar *unit;
	const gchar *words;

	g_return_val_if_fail(effect != NULL, NULL);

	nick = lf_enum_to_nick(LF_TYPE_CONTENT_EFFECT_KIND, (gint)effect->kind);
	words = "";
	unit = "%";
	switch (effect->kind) {
	case LF_CONTENT_EFFECT_ATTACK_DAMAGE:
		words = "attack damage";
		break;
	case LF_CONTENT_EFFECT_TO_HIT:
		words = "chance to hit";
		unit = "";
		break;
	case LF_CONTENT_EFFECT_ARMOR:
		words = "armour";
		unit = "";
		break;
	case LF_CONTENT_EFFECT_GOLD:
		words = "gold found";
		break;
	case LF_CONTENT_EFFECT_PRICE:
		words = "better prices";
		break;
	case LF_CONTENT_EFFECT_MOVE_SPEED:
		words = "movement speed";
		break;
	case LF_CONTENT_EFFECT_SPELL_COST:
		words = "cheaper spells";
		break;
	case LF_CONTENT_EFFECT_SPELL_MAGNITUDE:
		words = "spell magnitude";
		break;
	case LF_CONTENT_EFFECT_COUNT:
	default:
		words = nick != NULL ? nick : "?";
		break;
	}
	return g_strdup_printf("%+d%s %s", effect->amount, unit, words);
}
