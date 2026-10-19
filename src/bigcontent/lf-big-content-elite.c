/*
 * lf-big-content-elite.c - Elite Gates in the offline game
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.4 (docs/bigcontent/elite-gates.org).  An Elite Gate is
 * one of M13's Oblivion gates (LfGates) that this file opens on a
 * schedule of its own and marks: its plane's Daedra and its warden are
 * made stronger by the grade's multipliers (after the gates' own
 * scaling), it collapses after the grade's shorter lifetime, and
 * closing it by the sigil pays the grade's reward (gold, a gear piece,
 * a sigil of the grade's set, Firmament points).  LfGates itself is not
 * changed: everything here is the gates' public API and hooks.
 */

#include "librefall.h"
#include "bigcontent/lf-big-content-private.h"

#include <math.h>
#include <string.h>

void
bc_elite_free_open(BcEliteOpen *open)
{
	if (open == NULL)
		return;
	g_free(open->grade);
	g_free(open);
}

void
bc_elite_reset(LfBigContent *self)
{
	bc_elite_free_open(self->elite);
	self->elite = NULL;
	g_ptr_array_set_size(self->elite_windows, 0);
}

/* the grade's seed: a window's draw does not depend on anything drawn before */
static guint32
grade_seed(
	LfBigContent        *self,
	const LfEliteGateDef *def
){
	return (guint32)(bc_seed(self, g_str_hash(def->id), 0xe11e7ULL) & 0xffffffffu);
}

/* the open gate when it is the Elite Gate we opened (a stale mark is dropped) */
static LfGate *
open_elite_gate(LfBigContent *self)
{
	LfGates *gates;
	LfGate *gate;

	if (self->elite == NULL || self->session == NULL)
		return NULL;
	gates = lf_gates_get_for_session(self->session);
	gate = gates != NULL ? lf_gates_get_open(gates) : NULL;
	if (gate == NULL || gate->id != self->elite->gate_id) {
		if (gate != NULL)
			lf_gate_unref(gate);
		bc_elite_free_open(self->elite);
		self->elite = NULL;
		return NULL;
	}
	return gate;
}

const gchar *
lf_big_content_get_elite_grade(LfBigContent *self)
{
	LfGate *gate;

	g_return_val_if_fail(LF_IS_BIG_CONTENT(self), NULL);

	gate = open_elite_gate(self);
	if (gate == NULL)
		return NULL;
	lf_gate_unref(gate);
	return self->elite->grade;
}

guint64
lf_big_content_get_elite_next_opening(
	LfBigContent *self,
	const gchar  *grade_id
){
	const LfEliteGateDef *def;
	BcWindow *cursor;

	g_return_val_if_fail(LF_IS_BIG_CONTENT(self), 0);

	def = lf_content_catalogue_find_elite_gate(self->catalogue, grade_id);
	if (def == NULL || !lf_big_content_is_enabled(self))
		return 0;
	cursor = bc_window_get(self->elite_windows, def->id);
	return bc_window_peek(cursor, grade_seed(self, def), def->interval_hours, def->chance);
}

/* the conditions of a grade right now */
static gboolean
grade_ready(
	LfBigContent         *self,
	const LfEliteGateDef *def,
	GError              **error
){
	LfGates *gates;
	LfGate *open;

	if (!lf_big_content_is_enabled(self) || !bc_option_bool(self, "bigcontent-elite-gates")) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "Elite Gates are off (bigcontent.enabled, bigcontent.elite-gates)");
		return FALSE;
	}
	gates = self->session != NULL ? lf_gates_get_for_session(self->session) : NULL;
	if (gates == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "there are no Oblivion gates in this session");
		return FALSE;
	}
	if (bc_player_level(self) < def->min_level) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the %s opens for level %d and above", def->name,
		            def->min_level);
		return FALSE;
	}
	open = lf_gates_get_open(gates);
	if (open != NULL) {
		lf_gate_unref(open);
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "an Oblivion gate is open already");
		return FALSE;
	}
	return TRUE;
}

/* opens the gate and marks it ours */
static gboolean
open_grade(
	LfBigContent         *self,
	const LfEliteGateDef *def,
	GError              **error
){
	g_autoptr(LfGate) gate = NULL;
	g_autofree gchar *line = NULL;
	LfGates *gates;

	gates = lf_gates_get_for_session(self->session);
	gate = lf_gates_open_near_player(gates, error);
	if (gate == NULL)
		return FALSE;
	bc_elite_free_open(self->elite);
	self->elite = g_new0(BcEliteOpen, 1);
	self->elite->grade = g_strdup(def->id);
	self->elite->gate_id = gate->id;
	self->elite->level = gate->level;
	line = g_strdup_printf(LF_TR("An %s tears open near %s."), def->name, gate->town);
	bc_announce(self, line);
	bc_emit_event(self, "elite-opened", def->id, (gint)gate->id);
	return TRUE;
}

gboolean
lf_big_content_open_elite_gate(
	LfBigContent  *self,
	const gchar   *grade_id,
	GError       **error
){
	const LfEliteGateDef *def;

	g_return_val_if_fail(LF_IS_BIG_CONTENT(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	def = lf_content_catalogue_find_elite_gate(self->catalogue, grade_id);
	if (def == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no Elite Gate grade \"%s\"",
		            grade_id != NULL ? grade_id : "");
		return FALSE;
	}
	if (!grade_ready(self, def, error))
		return FALSE;
	return open_grade(self, def, error);
}

/* ------------------------------------------------------------------ */
/* The scheduler and the lifetime                                     */

/* the keep's warden, raised by the gates after the champion's promotion
 * that would undo a spawn-time scale: the grade's multipliers once */
static void
scale_warden(
	LfBigContent         *self,
	LfGates              *gates,
	const LfEliteGateDef *def
){
	LfEntityManager *entities;
	LfEntity *warden;
	gint value;

	entities = lf_session_get_entities(self->session);
	warden = entities != NULL ? lf_entity_manager_find(entities, lf_gates_get_warden(gates)) : NULL;
	if (warden == NULL || !LF_IS_ENEMY(warden))
		return;
	value = (gint)CLAMP(round((gdouble)lf_entity_get_max_health(warden) * def->health), 1.0, 1000000.0);
	lf_entity_set_max_health(warden, value);
	lf_entity_set_health(warden, value);
	lf_enemy_set_rank(LF_ENEMY(warden), lf_enemy_get_rank(LF_ENEMY(warden)),
	                  lf_enemy_get_affixes(LF_ENEMY(warden)),
	                  (gfloat)((gdouble)lf_enemy_get_damage_scale(LF_ENEMY(warden)) * def->damage));
	self->elite->warden_scaled = TRUE;
}

void
bc_elite_update(LfBigContent *self)
{
	LfGates *gates;
	LfGate *gate;
	guint64 now;
	guint i;

	if (!bc_option_bool(self, "bigcontent-elite-gates") || self->session == NULL)
		return;
	gates = lf_gates_get_for_session(self->session);
	if (gates == NULL)
		return;
	now = bc_now(self);

	/* the open Elite Gate: its warden stronger once, and it collapses after
	 * the grade's own lifetime */
	gate = open_elite_gate(self);
	if (gate != NULL) {
		const LfEliteGateDef *def;

		def = lf_content_catalogue_find_elite_gate(self->catalogue, self->elite->grade);
		if (def != NULL && !self->elite->warden_scaled && lf_gates_get_warden(gates) != 0)
			scale_warden(self, gates, def);
		if (def != NULL && now >= gate->opened_at + (guint64)def->lifetime_hours * BC_HOUR)
			lf_gates_close(gates, LF_GATE_CLOSE_COLLAPSED);
		lf_gate_unref(gate);
		return;
	}

	/* the windows of the ordinary gates' scheduler, one cursor per grade; the
	 * scheduler only opens gates while M13's own are on */
	if (!lf_gates_is_enabled(gates))
		return;
	for (i = 0; i < lf_content_catalogue_get_elite_gate_count(self->catalogue); i++) {
		g_autoptr(GError) error = NULL;
		const LfEliteGateDef *def;
		BcWindow *cursor;
		guint closed;

		def = lf_content_catalogue_get_elite_gate(self->catalogue, i);
		cursor = bc_window_get(self->elite_windows, def->id);
		if (!bc_window_draw(cursor, grade_seed(self, def), def->interval_hours, def->chance, now))
			continue;
		/* a window that comes when the conditions fail is lost */
		closed = lf_gates_get_closed_count(gates);
		if (closed < def->closed_gates || !grade_ready(self, def, &error))
			continue;
		if (!open_grade(self, def, &error))
			g_message("big content: no %s: %s", def->name, error->message);
		else
			break;
	}
}

/* ------------------------------------------------------------------ */
/* The plane's Daedra and the warden                                  */

void
bc_elite_on_spawned(
	LfBigContent *self,
	LfEnemy      *enemy
){
	const LfEliteGateDef *def;
	LfGates *gates;
	LfGate *gate;
	LfEntity *entity;
	gint value;

	if (self->elite == NULL || self->session == NULL)
		return;
	gates = lf_gates_get_for_session(self->session);
	if (gates == NULL || !lf_gates_is_in_plane(gates))
		return;
	gate = open_elite_gate(self);
	if (gate == NULL)
		return;
	/* the warden stands after the stone is placed and before the gates
	 * know it: that spawn is scaled by the update, after its promotion */
	{
		gfloat stone[3];
		gboolean is_warden;

		is_warden = lf_gates_get_warden(gates) == 0 && !gate->warden_slain &&
		            lf_gates_get_sigil_position(gates, stone);
		lf_gate_unref(gate);
		if (is_warden)
			return;
	}
	def = lf_content_catalogue_find_elite_gate(self->catalogue, self->elite->grade);
	if (def == NULL)
		return;

	/* after the gates' own scaling: the grade's multipliers on top */
	entity = LF_ENTITY(enemy);
	value = (gint)CLAMP(round((gdouble)lf_entity_get_max_health(entity) * def->health), 1.0, 1000000.0);
	lf_entity_set_max_health(entity, value);
	lf_entity_set_health(entity, value);
	lf_enemy_set_rank(enemy, lf_enemy_get_rank(enemy), lf_enemy_get_affixes(enemy),
	                  (gfloat)((gdouble)lf_enemy_get_damage_scale(enemy) * def->damage));
}

/* ------------------------------------------------------------------ */
/* Closing it                                                         */

void
bc_elite_on_gate_closed(
	LfBigContent *self,
	LfHookEvent  *event
){
	g_autofree gchar *line = NULL;
	g_autofree gchar *key = NULL;
	const LfEliteGateDef *def;
	const gchar *reason;
	gint level;

	if (self->elite == NULL ||
	    (guint)lf_hook_event_get_int(event, "id", 0) != self->elite->gate_id)
		return;
	def = lf_content_catalogue_find_elite_gate(self->catalogue, self->elite->grade);
	reason = lf_hook_event_get_string(event, "reason");
	level = MAX(def != NULL ? def->min_level : 1, lf_hook_event_get_int(event, "level", 1));
	if (def != NULL && g_strcmp0(reason, "sigil") == 0) {
		key = g_strdup_printf("elite:%s", def->id);
		line = g_strdup_printf(LF_TR("The %s is closed: the sigil is yours."), def->name);
		bc_announce(self, line);
		lf_big_content_give_reward(self, &def->reward, level, lf_big_content_get_party_size(self), key,
		                           bc_seed(self, self->elite->gate_id, 0xe11ULL), NULL);
		bc_emit_event(self, "elite-closed", def->id, 1);
	} else if (def != NULL) {
		line = g_strdup_printf(LF_TR("The %s collapses; its sigil is lost."), def->name);
		bc_announce(self, line);
		bc_emit_event(self, "elite-closed", def->id, 0);
	}
	bc_elite_free_open(self->elite);
	self->elite = NULL;
}

/* ------------------------------------------------------------------ */
/* Saving                                                             */

GVariant *
bc_elite_save(LfBigContent *self)
{
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert_value(&dict, "windows", bc_windows_save(self->elite_windows));
	g_variant_dict_insert(&dict, "open", "b", self->elite != NULL);
	if (self->elite != NULL) {
		g_variant_dict_insert(&dict, "grade", "s", self->elite->grade);
		g_variant_dict_insert(&dict, "gate", "u", (guint32)self->elite->gate_id);
		g_variant_dict_insert(&dict, "level", "i", (gint32)self->elite->level);
		g_variant_dict_insert(&dict, "warden-scaled", "b", self->elite->warden_scaled);
	}
	return g_variant_dict_end(&dict);
}

gboolean
bc_elite_restore(
	LfBigContent  *self,
	GVariant      *value,
	GPtrArray    **out_windows,
	BcEliteOpen  **out_open,
	GError       **error
){
	g_autoptr(GVariant) windows = NULL;
	g_autoptr(GPtrArray) staged = NULL;
	GVariantDict dict;
	const gchar *grade;
	guint32 gate;
	gint32 level;
	gboolean open;
	gboolean scaled;

	*out_windows = NULL;
	*out_open = NULL;
	g_variant_dict_init(&dict, value);
	windows = g_variant_dict_lookup_value(&dict, "windows", G_VARIANT_TYPE("a{st}"));
	staged = g_ptr_array_new_with_free_func(bc_window_free);
	if (windows == NULL || !bc_windows_restore(staged, windows) || !g_variant_dict_lookup(&dict, "open", "b", &open)) {
		g_variant_dict_clear(&dict);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "big content: the Elite Gate part is not valid");
		return FALSE;
	}
	if (open) {
		if (!g_variant_dict_lookup(&dict, "grade", "&s", &grade) || !g_variant_dict_lookup(&dict, "gate", "u", &gate) ||
		    !g_variant_dict_lookup(&dict, "level", "i", &level) ||
		    !g_variant_dict_lookup(&dict, "warden-scaled", "b", &scaled) || gate == 0 || level < 1 ||
		    lf_content_catalogue_find_elite_gate(self->catalogue, grade) == NULL) {
			g_variant_dict_clear(&dict);
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "big content: the open Elite Gate is not valid");
			return FALSE;
		}
		*out_open = g_new0(BcEliteOpen, 1);
		(*out_open)->grade = g_strdup(grade);
		(*out_open)->gate_id = gate;
		(*out_open)->level = level;
		(*out_open)->warden_scaled = scaled;
	}
	g_variant_dict_clear(&dict);
	*out_windows = g_steal_pointer(&staged);
	return TRUE;
}
