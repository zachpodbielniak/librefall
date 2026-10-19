/*
 * lf-content-ledger.c - what a character has earned of the big content
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.4.  See lf-content-ledger.h, docs/bigcontent/sigils.org
 * and docs/bigcontent/firmament.org.
 */

#include "librefall.h"

#include <string.h>

/* the most Firmament points a character can earn, and the most of one
 * sigil it can hold: bounds a hostile or corrupt state */
#define POINTS_LIMIT (10000u)
#define SIGIL_LIMIT (1000u)
#define CLEARS_LIMIT (1000000u)
#define KEY_LIMIT (96u)
#define TABLE_LIMIT (4096u)

struct _LfContentLedger {
	GObject              parent_instance;

	LfContentCatalogue  *catalogue;
	GHashTable          *sigils;     /* id -> GUINT_TO_POINTER(count) */
	GPtrArray           *attuned;    /* id, in order */
	guint                earned;
	GPtrArray           *nodes;      /* id, in unlock order */
	GHashTable          *lockouts;   /* key -> guint64 * */
	GHashTable          *clears;     /* key -> GUINT_TO_POINTER(count) */
	gint                 effects[LF_CONTENT_EFFECT_COUNT];
	gboolean             effects_valid;
};

G_DEFINE_FINAL_TYPE(LfContentLedger, lf_content_ledger, G_TYPE_OBJECT)

enum {
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
changed(LfContentLedger *self)
{
	self->effects_valid = FALSE;
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

static void
lf_content_ledger_finalize(GObject *object)
{
	LfContentLedger *self;

	self = LF_CONTENT_LEDGER(object);
	g_clear_pointer(&self->sigils, g_hash_table_unref);
	g_clear_pointer(&self->attuned, g_ptr_array_unref);
	g_clear_pointer(&self->nodes, g_ptr_array_unref);
	g_clear_pointer(&self->lockouts, g_hash_table_unref);
	g_clear_pointer(&self->clears, g_hash_table_unref);
	g_clear_pointer(&self->catalogue, lf_content_catalogue_unref);
	G_OBJECT_CLASS(lf_content_ledger_parent_class)->finalize(object);
}

static void
lf_content_ledger_class_init(LfContentLedgerClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_content_ledger_finalize;
	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
	                                       NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lf_content_ledger_init(LfContentLedger *self)
{
	self->sigils = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->attuned = g_ptr_array_new_with_free_func(g_free);
	self->nodes = g_ptr_array_new_with_free_func(g_free);
	self->lockouts = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	self->clears = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
}

LfContentLedger *
lf_content_ledger_new(LfContentCatalogue *catalogue)
{
	LfContentLedger *self;

	g_return_val_if_fail(catalogue != NULL, NULL);

	self = (LfContentLedger *)g_object_new(LF_TYPE_CONTENT_LEDGER, NULL);
	self->catalogue = lf_content_catalogue_ref(catalogue);
	return self;
}

LfContentCatalogue *
lf_content_ledger_get_catalogue(LfContentLedger *self)
{
	g_return_val_if_fail(LF_IS_CONTENT_LEDGER(self), NULL);
	return self->catalogue;
}

/* the ids stay; only what they mean changes */
void
lf_content_ledger_set_catalogue(
	LfContentLedger    *self,
	LfContentCatalogue *catalogue
){
	g_return_if_fail(LF_IS_CONTENT_LEDGER(self));
	g_return_if_fail(catalogue != NULL);

	if (catalogue == self->catalogue)
		return;
	lf_content_catalogue_ref(catalogue);
	lf_content_catalogue_unref(self->catalogue);
	self->catalogue = catalogue;
	changed(self);
}

void
lf_content_ledger_reset(LfContentLedger *self)
{
	g_return_if_fail(LF_IS_CONTENT_LEDGER(self));

	g_hash_table_remove_all(self->sigils);
	g_ptr_array_set_size(self->attuned, 0);
	g_ptr_array_set_size(self->nodes, 0);
	g_hash_table_remove_all(self->lockouts);
	g_hash_table_remove_all(self->clears);
	self->earned = 0;
	changed(self);
}

/* the index of @id in a list of ids, -1 when it is not there */
static gint
index_of(
	GPtrArray    *list,
	const gchar  *id
){
	guint i;

	for (i = 0; i < list->len; i++) {
		if (g_strcmp0((const gchar *)g_ptr_array_index(list, i), id) == 0)
			return (gint)i;
	}
	return -1;
}

/* ------------------------------------------------------------------ */
/* Sigils                                                             */

gboolean
lf_content_ledger_add_sigil(
	LfContentLedger  *self,
	const gchar      *piece_id,
	guint             count,
	GError          **error
){
	guint have;

	g_return_val_if_fail(LF_IS_CONTENT_LEDGER(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (lf_content_catalogue_find_sigil_piece(self->catalogue, piece_id, NULL) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no sigil \"%s\"", piece_id != NULL ? piece_id : "");
		return FALSE;
	}
	have = GPOINTER_TO_UINT(g_hash_table_lookup(self->sigils, piece_id));
	if (count == 0 || count > SIGIL_LIMIT || have + count > SIGIL_LIMIT) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "cannot hold %u more of sigil \"%s\" (%u held)", count,
		            piece_id, have);
		return FALSE;
	}
	g_hash_table_insert(self->sigils, g_strdup(piece_id), GUINT_TO_POINTER(have + count));
	changed(self);
	return TRUE;
}

guint
lf_content_ledger_get_sigil_count(
	LfContentLedger *self,
	const gchar     *piece_id
){
	g_return_val_if_fail(LF_IS_CONTENT_LEDGER(self), 0);
	return piece_id != NULL ? GPOINTER_TO_UINT(g_hash_table_lookup(self->sigils, piece_id)) : 0;
}

gboolean
lf_content_ledger_attune(
	LfContentLedger  *self,
	const gchar      *piece_id,
	GError          **error
){
	const LfSigilPiece *piece;
	gint give_way;
	guint i;

	g_return_val_if_fail(LF_IS_CONTENT_LEDGER(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	piece = lf_content_catalogue_find_sigil_piece(self->catalogue, piece_id, NULL);
	if (piece == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no sigil \"%s\"", piece_id != NULL ? piece_id : "");
		return FALSE;
	}
	if (lf_content_ledger_get_sigil_count(self, piece_id) == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "you do not own the sigil \"%s\"", piece_id);
		return FALSE;
	}
	if (index_of(self->attuned, piece_id) >= 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the sigil \"%s\" is attuned already", piece_id);
		return FALSE;
	}

	/* a sigil in the same slot gives way; otherwise a free slot is needed */
	give_way = -1;
	for (i = 0; i < self->attuned->len; i++) {
		const LfSigilPiece *other;

		other = lf_content_catalogue_find_sigil_piece(self->catalogue,
		                                              (const gchar *)g_ptr_array_index(self->attuned, i), NULL);
		if (other != NULL && g_strcmp0(other->slot, piece->slot) == 0)
			give_way = (gint)i;
	}
	if (give_way < 0 && self->attuned->len >= (guint)LF_SIGIL_SLOTS) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "all %d sigil slots are in use", LF_SIGIL_SLOTS);
		return FALSE;
	}
	if (give_way >= 0)
		g_ptr_array_remove_index(self->attuned, (guint)give_way);
	g_ptr_array_add(self->attuned, g_strdup(piece_id));
	changed(self);
	return TRUE;
}

gboolean
lf_content_ledger_unattune(
	LfContentLedger *self,
	const gchar     *piece_id
){
	gint at;

	g_return_val_if_fail(LF_IS_CONTENT_LEDGER(self), FALSE);

	at = index_of(self->attuned, piece_id);
	if (at < 0)
		return FALSE;
	g_ptr_array_remove_index(self->attuned, (guint)at);
	changed(self);
	return TRUE;
}

gboolean
lf_content_ledger_is_attuned(
	LfContentLedger *self,
	const gchar     *piece_id
){
	g_return_val_if_fail(LF_IS_CONTENT_LEDGER(self), FALSE);
	return index_of(self->attuned, piece_id) >= 0;
}

static GPtrArray *
copy_ids(GPtrArray *list)
{
	GPtrArray *copy;
	guint i;

	copy = g_ptr_array_new_with_free_func(g_free);
	for (i = 0; i < list->len; i++)
		g_ptr_array_add(copy, g_strdup((const gchar *)g_ptr_array_index(list, i)));
	return copy;
}

GPtrArray *
lf_content_ledger_list_attuned(LfContentLedger *self)
{
	g_return_val_if_fail(LF_IS_CONTENT_LEDGER(self), NULL);
	return copy_ids(self->attuned);
}

static gint
compare_ids(
	gconstpointer a,
	gconstpointer b
){
	return g_strcmp0(*(const gchar * const *)a, *(const gchar * const *)b);
}

GPtrArray *
lf_content_ledger_list_sigils(LfContentLedger *self)
{
	GPtrArray *list;
	GHashTableIter iter;
	gpointer key;

	g_return_val_if_fail(LF_IS_CONTENT_LEDGER(self), NULL);

	list = g_ptr_array_new_with_free_func(g_free);
	g_hash_table_iter_init(&iter, self->sigils);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		g_ptr_array_add(list, g_strdup((const gchar *)key));
	g_ptr_array_sort(list, compare_ids);
	return list;
}

guint
lf_content_ledger_get_set_pieces(
	LfContentLedger *self,
	const gchar     *set_id
){
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_CONTENT_LEDGER(self), 0);

	count = 0;
	for (i = 0; i < self->attuned->len; i++) {
		const LfSigilSet *set;

		set = NULL;
		if (lf_content_catalogue_find_sigil_piece(self->catalogue, (const gchar *)g_ptr_array_index(self->attuned, i),
		                                          &set) != NULL && g_strcmp0(set->id, set_id) == 0)
			count++;
	}
	return count;
}

const gchar *
lf_content_ledger_roll_sigil(
	LfContentLedger *self,
	const gchar     *set_id,
	guint64          seed
){
	const LfSigilSet *set;
	guint fewest;
	guint ties;
	guint pick;
	guint i;

	g_return_val_if_fail(LF_IS_CONTENT_LEDGER(self), NULL);

	set = lf_content_catalogue_find_sigil_set(self->catalogue, set_id);
	if (set == NULL)
		return NULL;

	/* the pieces owned fewest of; the seed picks among the ties */
	fewest = G_MAXUINT;
	for (i = 0; i < set->pieces->len; i++) {
		const LfSigilPiece *piece;

		piece = (const LfSigilPiece *)g_ptr_array_index(set->pieces, i);
		fewest = MIN(fewest, lf_content_ledger_get_sigil_count(self, piece->id));
	}
	ties = 0;
	for (i = 0; i < set->pieces->len; i++) {
		const LfSigilPiece *piece;

		piece = (const LfSigilPiece *)g_ptr_array_index(set->pieces, i);
		if (lf_content_ledger_get_sigil_count(self, piece->id) == fewest)
			ties++;
	}
	pick = (guint)(seed % (guint64)ties);
	for (i = 0; i < set->pieces->len; i++) {
		const LfSigilPiece *piece;

		piece = (const LfSigilPiece *)g_ptr_array_index(set->pieces, i);
		if (lf_content_ledger_get_sigil_count(self, piece->id) != fewest)
			continue;
		if (pick == 0)
			return piece->id;
		pick--;
	}
	return NULL;
}

/* ------------------------------------------------------------------ */
/* The Firmament                                                      */

static guint
spent_of(LfContentLedger *self)
{
	guint spent;
	guint i;

	spent = 0;
	for (i = 0; i < self->nodes->len; i++) {
		const LfFirmamentNode *node;

		node = lf_content_catalogue_find_node(self->catalogue, (const gchar *)g_ptr_array_index(self->nodes, i));
		if (node != NULL)
			spent += node->cost;
	}
	return spent;
}

void
lf_content_ledger_add_points(
	LfContentLedger *self,
	guint            points
){
	g_return_if_fail(LF_IS_CONTENT_LEDGER(self));

	if (points == 0 || self->earned >= POINTS_LIMIT)
		return;
	self->earned = MIN(self->earned + points, POINTS_LIMIT);
	changed(self);
}

guint
lf_content_ledger_get_points_earned(LfContentLedger *self)
{
	g_return_val_if_fail(LF_IS_CONTENT_LEDGER(self), 0);
	return self->earned;
}

guint
lf_content_ledger_get_points_spent(LfContentLedger *self)
{
	g_return_val_if_fail(LF_IS_CONTENT_LEDGER(self), 0);
	return spent_of(self);
}

guint
lf_content_ledger_get_points_free(LfContentLedger *self)
{
	guint spent;

	g_return_val_if_fail(LF_IS_CONTENT_LEDGER(self), 0);

	spent = spent_of(self);
	return self->earned > spent ? self->earned - spent : 0;
}

gboolean
lf_content_ledger_unlock_node(
	LfContentLedger  *self,
	const gchar      *node_id,
	GError          **error
){
	const LfFirmamentNode *node;
	guint i;

	g_return_val_if_fail(LF_IS_CONTENT_LEDGER(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	node = lf_content_catalogue_find_node(self->catalogue, node_id);
	if (node == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no star \"%s\"", node_id != NULL ? node_id : "");
		return FALSE;
	}
	if (index_of(self->nodes, node_id) >= 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the star \"%s\" is unlocked already", node_id);
		return FALSE;
	}
	for (i = 0; i < node->requires->len; i++) {
		const gchar *req;

		req = (const gchar *)g_ptr_array_index(node->requires, i);
		if (index_of(self->nodes, req) < 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the star \"%s\" needs the star \"%s\" first",
			            node_id, req);
			return FALSE;
		}
	}
	if (lf_content_ledger_get_points_free(self) < node->cost) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the star \"%s\" costs %u points, %u are free",
		            node_id, node->cost, lf_content_ledger_get_points_free(self));
		return FALSE;
	}
	g_ptr_array_add(self->nodes, g_strdup(node_id));
	changed(self);
	return TRUE;
}

gboolean
lf_content_ledger_refund_node(
	LfContentLedger  *self,
	const gchar      *node_id,
	GError          **error
){
	gint at;
	guint i;

	g_return_val_if_fail(LF_IS_CONTENT_LEDGER(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (lf_content_catalogue_find_node(self->catalogue, node_id) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no star \"%s\"", node_id != NULL ? node_id : "");
		return FALSE;
	}
	at = index_of(self->nodes, node_id);
	if (at < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the star \"%s\" is not unlocked", node_id);
		return FALSE;
	}
	/* a star another unlocked star requires stays */
	for (i = 0; i < self->nodes->len; i++) {
		const LfFirmamentNode *other;

		other = lf_content_catalogue_find_node(self->catalogue, (const gchar *)g_ptr_array_index(self->nodes, i));
		if (other != NULL && index_of(other->requires, node_id) >= 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the star \"%s\" is needed by the star \"%s\"",
			            node_id, other->id);
			return FALSE;
		}
	}
	g_ptr_array_remove_index(self->nodes, (guint)at);
	changed(self);
	return TRUE;
}

guint
lf_content_ledger_respec(LfContentLedger *self)
{
	guint spent;

	g_return_val_if_fail(LF_IS_CONTENT_LEDGER(self), 0);

	spent = spent_of(self);
	if (self->nodes->len == 0)
		return 0;
	g_ptr_array_set_size(self->nodes, 0);
	changed(self);
	return spent;
}

gboolean
lf_content_ledger_is_node_unlocked(
	LfContentLedger *self,
	const gchar     *node_id
){
	g_return_val_if_fail(LF_IS_CONTENT_LEDGER(self), FALSE);
	return index_of(self->nodes, node_id) >= 0;
}

GPtrArray *
lf_content_ledger_list_nodes(LfContentLedger *self)
{
	g_return_val_if_fail(LF_IS_CONTENT_LEDGER(self), NULL);
	return copy_ids(self->nodes);
}

/* ------------------------------------------------------------------ */
/* The effects                                                        */

static void
add_effects(
	LfContentLedger  *self,
	const GArray     *effects
){
	guint i;

	for (i = 0; i < effects->len; i++) {
		const LfContentEffect *effect;

		effect = &g_array_index(effects, LfContentEffect, i);
		if ((guint)effect->kind < (guint)LF_CONTENT_EFFECT_COUNT)
			self->effects[effect->kind] += effect->amount;
	}
}

static void
compute_effects(LfContentLedger *self)
{
	guint i;
	guint j;

	memset(self->effects, 0, sizeof(self->effects));
	/* every set's bonuses its attuned pieces reach */
	for (i = 0; i < lf_content_catalogue_get_sigil_set_count(self->catalogue); i++) {
		const LfSigilSet *set;
		guint pieces;

		set = lf_content_catalogue_get_sigil_set(self->catalogue, i);
		pieces = lf_content_ledger_get_set_pieces(self, set->id);
		for (j = 0; j < set->bonuses->len; j++) {
			const LfSigilBonus *bonus;

			bonus = (const LfSigilBonus *)g_ptr_array_index(set->bonuses, j);
			if (pieces >= bonus->pieces)
				add_effects(self, bonus->effects);
		}
	}
	/* the unlocked stars */
	for (i = 0; i < self->nodes->len; i++) {
		const LfFirmamentNode *node;

		node = lf_content_catalogue_find_node(self->catalogue, (const gchar *)g_ptr_array_index(self->nodes, i));
		if (node != NULL)
			add_effects(self, node->effects);
	}
	self->effects_valid = TRUE;
}

gint
lf_content_ledger_get_effect(
	LfContentLedger     *self,
	LfContentEffectKind  kind
){
	g_return_val_if_fail(LF_IS_CONTENT_LEDGER(self), 0);

	if ((guint)kind >= (guint)LF_CONTENT_EFFECT_COUNT)
		return 0;
	if (!self->effects_valid)
		compute_effects(self);
	return self->effects[kind];
}

gboolean
lf_content_ledger_has_effects(LfContentLedger *self)
{
	guint i;

	g_return_val_if_fail(LF_IS_CONTENT_LEDGER(self), FALSE);

	if (!self->effects_valid)
		compute_effects(self);
	for (i = 0; i < (guint)LF_CONTENT_EFFECT_COUNT; i++) {
		if (self->effects[i] != 0)
			return TRUE;
	}
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* Lockouts and clears                                                */

void
lf_content_ledger_set_lockout(
	LfContentLedger *self,
	const gchar     *key,
	guint64          until
){
	guint64 *value;

	g_return_if_fail(LF_IS_CONTENT_LEDGER(self));
	g_return_if_fail(key != NULL && key[0] != '\0' && strlen(key) <= KEY_LIMIT);

	value = g_new(guint64, 1);
	*value = until;
	g_hash_table_insert(self->lockouts, g_strdup(key), value);
	changed(self);
}

guint64
lf_content_ledger_get_lockout(
	LfContentLedger *self,
	const gchar     *key
){
	const guint64 *value;

	g_return_val_if_fail(LF_IS_CONTENT_LEDGER(self), 0);

	value = key != NULL ? (const guint64 *)g_hash_table_lookup(self->lockouts, key) : NULL;
	return value != NULL ? *value : 0;
}

gboolean
lf_content_ledger_is_locked(
	LfContentLedger *self,
	const gchar     *key,
	guint64          now
){
	return lf_content_ledger_get_lockout(self, key) > now;
}

guint
lf_content_ledger_prune_lockouts(
	LfContentLedger *self,
	guint64          now
){
	GHashTableIter iter;
	gpointer value;
	guint removed;

	g_return_val_if_fail(LF_IS_CONTENT_LEDGER(self), 0);

	removed = 0;
	g_hash_table_iter_init(&iter, self->lockouts);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		if (*(const guint64 *)value <= now) {
			g_hash_table_iter_remove(&iter);
			removed++;
		}
	}
	if (removed > 0)
		changed(self);
	return removed;
}

void
lf_content_ledger_add_clear(
	LfContentLedger *self,
	const gchar     *key
){
	guint have;

	g_return_if_fail(LF_IS_CONTENT_LEDGER(self));
	g_return_if_fail(key != NULL && key[0] != '\0' && strlen(key) <= KEY_LIMIT);

	have = GPOINTER_TO_UINT(g_hash_table_lookup(self->clears, key));
	g_hash_table_insert(self->clears, g_strdup(key), GUINT_TO_POINTER(MIN(have + 1, CLEARS_LIMIT)));
	changed(self);
}

guint
lf_content_ledger_get_clears(
	LfContentLedger *self,
	const gchar     *key
){
	g_return_val_if_fail(LF_IS_CONTENT_LEDGER(self), 0);
	return key != NULL ? GPOINTER_TO_UINT(g_hash_table_lookup(self->clears, key)) : 0;
}

/* ------------------------------------------------------------------ */
/* Persistence                                                        */

GVariant *
lf_content_ledger_save_state(LfContentLedger *self)
{
	GVariantBuilder sigils;
	GVariantBuilder attuned;
	GVariantBuilder nodes;
	GVariantBuilder lockouts;
	GVariantBuilder clears;
	GVariantDict dict;
	g_autoptr(GPtrArray) sorted = NULL;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	guint i;

	g_return_val_if_fail(LF_IS_CONTENT_LEDGER(self), NULL);

	/* sorted so the same ledger always saves the same bytes */
	g_variant_builder_init(&sigils, G_VARIANT_TYPE("a{su}"));
	sorted = lf_content_ledger_list_sigils(self);
	for (i = 0; i < sorted->len; i++)
		g_variant_builder_add(&sigils, "{su}", (const gchar *)g_ptr_array_index(sorted, i),
		                      (guint32)GPOINTER_TO_UINT(g_hash_table_lookup(self->sigils,
		                                                g_ptr_array_index(sorted, i))));
	g_variant_builder_init(&attuned, G_VARIANT_TYPE("as"));
	for (i = 0; i < self->attuned->len; i++)
		g_variant_builder_add(&attuned, "s", (const gchar *)g_ptr_array_index(self->attuned, i));
	g_variant_builder_init(&nodes, G_VARIANT_TYPE("as"));
	for (i = 0; i < self->nodes->len; i++)
		g_variant_builder_add(&nodes, "s", (const gchar *)g_ptr_array_index(self->nodes, i));
	g_variant_builder_init(&lockouts, G_VARIANT_TYPE("a{st}"));
	g_hash_table_iter_init(&iter, self->lockouts);
	while (g_hash_table_iter_next(&iter, &key, &value))
		g_variant_builder_add(&lockouts, "{st}", (const gchar *)key, *(const guint64 *)value);
	g_variant_builder_init(&clears, G_VARIANT_TYPE("a{su}"));
	g_hash_table_iter_init(&iter, self->clears);
	while (g_hash_table_iter_next(&iter, &key, &value))
		g_variant_builder_add(&clears, "{su}", (const gchar *)key, (guint32)GPOINTER_TO_UINT(value));

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert_value(&dict, "sigils", g_variant_builder_end(&sigils));
	g_variant_dict_insert_value(&dict, "attuned", g_variant_builder_end(&attuned));
	g_variant_dict_insert(&dict, "earned", "u", (guint32)self->earned);
	g_variant_dict_insert_value(&dict, "nodes", g_variant_builder_end(&nodes));
	g_variant_dict_insert_value(&dict, "lockouts", g_variant_builder_end(&lockouts));
	g_variant_dict_insert_value(&dict, "clears", g_variant_builder_end(&clears));
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

static gboolean
bad_state(
	GError      **error,
	const gchar  *why
){
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "big content ledger: %s", why);
	return FALSE;
}

/* an id read from a state: 1 .. KEY_LIMIT bytes of valid UTF-8 */
static gboolean
key_ok(const gchar *key)
{
	return key != NULL && key[0] != '\0' && strlen(key) <= KEY_LIMIT && g_utf8_validate(key, -1, NULL);
}

gboolean
lf_content_ledger_restore_state(
	LfContentLedger  *self,
	GVariant         *state,
	GError          **error
){
	g_autoptr(GHashTable) sigils = NULL;
	g_autoptr(GHashTable) lockouts = NULL;
	g_autoptr(GHashTable) clears = NULL;
	g_autoptr(GPtrArray) attuned = NULL;
	g_autoptr(GPtrArray) nodes = NULL;
	g_autoptr(GVariant) value = NULL;
	GVariantDict dict;
	GVariantIter iter;
	const gchar *key;
	guint32 count;
	guint64 until;
	guint32 earned;
	guint spent;
	guint i;
	guint j;

	g_return_val_if_fail(LF_IS_CONTENT_LEDGER(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT))
		return bad_state(error, "the state is not an a{sv}");

	sigils = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	lockouts = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	clears = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	attuned = g_ptr_array_new_with_free_func(g_free);
	nodes = g_ptr_array_new_with_free_func(g_free);
	g_variant_dict_init(&dict, state);

	/* --- the sigils --- */
	value = g_variant_dict_lookup_value(&dict, "sigils", G_VARIANT_TYPE("a{su}"));
	if (value == NULL) {
		g_variant_dict_clear(&dict);
		return bad_state(error, "\"sigils\" is missing or not a{su}");
	}
	if (g_variant_n_children(value) > TABLE_LIMIT) {
		g_variant_dict_clear(&dict);
		return bad_state(error, "too many sigils");
	}
	g_variant_iter_init(&iter, value);
	while (g_variant_iter_next(&iter, "{&su}", &key, &count)) {
		if (!key_ok(key) || count == 0 || count > SIGIL_LIMIT || g_hash_table_contains(sigils, key)) {
			g_variant_dict_clear(&dict);
			return bad_state(error, "a sigil's id or count is wrong");
		}
		g_hash_table_insert(sigils, g_strdup(key), GUINT_TO_POINTER(count));
	}
	g_clear_pointer(&value, g_variant_unref);

	/* --- the attuned sigils: owned, one a slot, within the slots --- */
	value = g_variant_dict_lookup_value(&dict, "attuned", G_VARIANT_TYPE_STRING_ARRAY);
	if (value == NULL || g_variant_n_children(value) > (gsize)LF_SIGIL_SLOTS) {
		g_variant_dict_clear(&dict);
		return bad_state(error, "\"attuned\" is missing, not as, or past the slots");
	}
	g_variant_iter_init(&iter, value);
	while (g_variant_iter_next(&iter, "&s", &key)) {
		const LfSigilPiece *piece;

		piece = lf_content_catalogue_find_sigil_piece(self->catalogue, key, NULL);
		if (!key_ok(key) || !g_hash_table_contains(sigils, key) || index_of(attuned, key) >= 0) {
			g_variant_dict_clear(&dict);
			return bad_state(error, "an attuned sigil is not owned or listed twice");
		}
		if (piece != NULL) {
			for (i = 0; i < attuned->len; i++) {
				const LfSigilPiece *other;

				other = lf_content_catalogue_find_sigil_piece(self->catalogue,
				                                              (const gchar *)g_ptr_array_index(attuned, i), NULL);
				if (other != NULL && g_strcmp0(other->slot, piece->slot) == 0) {
					g_variant_dict_clear(&dict);
					return bad_state(error, "two attuned sigils share a slot");
				}
			}
		}
		g_ptr_array_add(attuned, g_strdup(key));
	}
	g_clear_pointer(&value, g_variant_unref);

	/* --- the Firmament --- */
	if (!g_variant_dict_lookup(&dict, "earned", "u", &earned) || earned > POINTS_LIMIT) {
		g_variant_dict_clear(&dict);
		return bad_state(error, "\"earned\" is missing or past the limit");
	}
	value = g_variant_dict_lookup_value(&dict, "nodes", G_VARIANT_TYPE_STRING_ARRAY);
	if (value == NULL || g_variant_n_children(value) > TABLE_LIMIT) {
		g_variant_dict_clear(&dict);
		return bad_state(error, "\"nodes\" is missing or not as");
	}
	g_variant_iter_init(&iter, value);
	while (g_variant_iter_next(&iter, "&s", &key)) {
		if (!key_ok(key) || index_of(nodes, key) >= 0) {
			g_variant_dict_clear(&dict);
			return bad_state(error, "a star is listed twice or has no id");
		}
		g_ptr_array_add(nodes, g_strdup(key));
	}
	g_clear_pointer(&value, g_variant_unref);
	spent = 0;
	for (i = 0; i < nodes->len; i++) {
		const LfFirmamentNode *node;

		node = lf_content_catalogue_find_node(self->catalogue, (const gchar *)g_ptr_array_index(nodes, i));
		if (node == NULL)
			continue;
		spent += node->cost;
		/* every requirement the catalogue knows was unlocked before it */
		for (j = 0; j < node->requires->len; j++) {
			gint at;

			at = index_of(nodes, (const gchar *)g_ptr_array_index(node->requires, j));
			if (at < 0 || (guint)at >= i) {
				g_variant_dict_clear(&dict);
				return bad_state(error, "a star is unlocked without the stars it requires");
			}
		}
	}
	if (spent > earned) {
		g_variant_dict_clear(&dict);
		return bad_state(error, "more points spent than earned");
	}

	/* --- lockouts and clears --- */
	value = g_variant_dict_lookup_value(&dict, "lockouts", G_VARIANT_TYPE("a{st}"));
	if (value == NULL || g_variant_n_children(value) > TABLE_LIMIT) {
		g_variant_dict_clear(&dict);
		return bad_state(error, "\"lockouts\" is missing or not a{st}");
	}
	g_variant_iter_init(&iter, value);
	while (g_variant_iter_next(&iter, "{&st}", &key, &until)) {
		guint64 *copy;

		if (!key_ok(key) || g_hash_table_contains(lockouts, key)) {
			g_variant_dict_clear(&dict);
			return bad_state(error, "a lockout's key is wrong");
		}
		copy = g_new(guint64, 1);
		*copy = until;
		g_hash_table_insert(lockouts, g_strdup(key), copy);
	}
	g_clear_pointer(&value, g_variant_unref);
	value = g_variant_dict_lookup_value(&dict, "clears", G_VARIANT_TYPE("a{su}"));
	if (value == NULL || g_variant_n_children(value) > TABLE_LIMIT) {
		g_variant_dict_clear(&dict);
		return bad_state(error, "\"clears\" is missing or not a{su}");
	}
	g_variant_iter_init(&iter, value);
	while (g_variant_iter_next(&iter, "{&su}", &key, &count)) {
		if (!key_ok(key) || count > CLEARS_LIMIT || g_hash_table_contains(clears, key)) {
			g_variant_dict_clear(&dict);
			return bad_state(error, "a clear's key or count is wrong");
		}
		g_hash_table_insert(clears, g_strdup(key), GUINT_TO_POINTER(count));
	}
	g_variant_dict_clear(&dict);

	/* --- everything is valid: take it --- */
	g_clear_pointer(&self->sigils, g_hash_table_unref);
	g_clear_pointer(&self->lockouts, g_hash_table_unref);
	g_clear_pointer(&self->clears, g_hash_table_unref);
	g_clear_pointer(&self->attuned, g_ptr_array_unref);
	g_clear_pointer(&self->nodes, g_ptr_array_unref);
	self->sigils = g_steal_pointer(&sigils);
	self->lockouts = g_steal_pointer(&lockouts);
	self->clears = g_steal_pointer(&clears);
	self->attuned = g_steal_pointer(&attuned);
	self->nodes = g_steal_pointer(&nodes);
	self->earned = earned;
	changed(self);
	return TRUE;
}
