/*
 * lf-script-api-bigcontent.c - lf.bigcontent.*: sigils, the Firmament,
 * super dungeons, Elite Gates and the sea serpent
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M19 unit U19.4), bound as the
 * nested table lf.bigcontent and the flat names lf_bigcontent_*.  It
 * drives the session's #LfBigContent (src/bigcontent/lf-big-content.h):
 *
 *   enabled() -> bool, party_size() -> int
 *   points() -> free Firmament points, points_earned() -> int,
 *   add_points(n[, reason])
 *   nodes() -> "id,id", unlock(id), refund(id), respec()
 *   sigils() -> "id:count,id:count", sigil_count(id) -> int,
 *   give_sigil(set[, seed]) -> id, attune(id), unattune(id),
 *   attuned() -> "id,id", set_pieces(set) -> int
 *   effect(kind) -> int       the ledger's total of an effect kind
 *   lockout(key) -> seconds, clears(key) -> int
 *   enter_super(id[, wing]), super_run() -> id | nil,
 *   super_cleared() -> int, keeper() -> load id | nil, abandon_super()
 *   open_elite(grade), elite_grade() -> id | nil,
 *   elite_next(grade) -> game seconds
 *   summon_serpent(id), serpent() -> id | nil, serpent_health(),
 *   serpent_max_health() -> int, serpent_phase() -> nick,
 *   serpent_position() -> "x,z" world units | nil, harpoon() -> int
 *   update([seconds])         one tick (tests, scripts)
 *   announcement() -> string | nil
 *   documents() -> int        the catalogue's documents (1 + mods' overlays)
 *   realm_serpent() -> name | nil  online: the realm's serpent drawn here
 *
 * A refusal (the option off, a level too low, a star without its
 * points) is a script error with the reason.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <string.h>

#define BC_HOST(fn) \
	static gboolean fn(LrgScripting *scripting, guint n_args, const GValue *args, \
	                   GValue *return_value, gpointer user_data, GError **error)

/* the session's big content */
static LfBigContent *
require_content(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	LfSession *session;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	return session != NULL ? lf_big_content_attach(session) : NULL;
}

static gboolean
has_arg(
	const GValue *args,
	guint         n_args,
	guint         index
){
	return index < n_args && G_IS_VALUE(&args[index]) &&
	       !(G_VALUE_HOLDS_POINTER(&args[index]) && g_value_get_pointer(&args[index]) == NULL);
}

/* ids joined by commas */
static gchar *
join_ids(GPtrArray *ids)
{
	GString *text;
	guint i;

	text = g_string_new(NULL);
	for (i = 0; i < ids->len; i++)
		g_string_append_printf(text, "%s%s", i > 0 ? "," : "", (const gchar *)g_ptr_array_index(ids, i));
	return g_string_free(text, FALSE);
}

BC_HOST(host_enabled)
{
	LfBigContent *content;

	(void)scripting;
	(void)args;
	content = require_content(user_data, "lf.bigcontent.enabled", n_args, 0, 0, error);
	if (content == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_big_content_is_enabled(content));
	return TRUE;
}

BC_HOST(host_party_size)
{
	LfBigContent *content;

	(void)scripting;
	(void)args;
	content = require_content(user_data, "lf.bigcontent.party_size", n_args, 0, 0, error);
	if (content == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_big_content_get_party_size(content));
	return TRUE;
}

BC_HOST(host_points)
{
	LfBigContent *content;

	(void)scripting;
	(void)args;
	content = require_content(user_data, "lf.bigcontent.points", n_args, 0, 0, error);
	if (content == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_content_ledger_get_points_free(lf_big_content_get_ledger(content)));
	return TRUE;
}

BC_HOST(host_points_earned)
{
	LfBigContent *content;

	(void)scripting;
	(void)args;
	content = require_content(user_data, "lf.bigcontent.points_earned", n_args, 0, 0, error);
	if (content == NULL)
		return FALSE;
	lf_script_return_int(return_value,
	                     (gint64)lf_content_ledger_get_points_earned(lf_big_content_get_ledger(content)));
	return TRUE;
}

BC_HOST(host_add_points)
{
	const gchar *reason;
	LfBigContent *content;
	gdouble points;

	(void)scripting;
	content = require_content(user_data, "lf.bigcontent.add_points", n_args, 1, 2, error);
	if (content == NULL || !lf_script_require_number("lf.bigcontent.add_points", args, 0, &points, error))
		return FALSE;
	reason = has_arg(args, n_args, 1) ? lf_script_require_string("lf.bigcontent.add_points", args, 1, error) : NULL;
	if (has_arg(args, n_args, 1) && reason == NULL)
		return FALSE;
	lf_big_content_add_points(content, points > 0.0 && points < 10000.0 ? (guint)points : 0, reason);
	lf_script_return_int(return_value, (gint64)lf_content_ledger_get_points_free(lf_big_content_get_ledger(content)));
	return TRUE;
}

BC_HOST(host_nodes)
{
	g_autoptr(GPtrArray) ids = NULL;
	g_autofree gchar *text = NULL;
	LfBigContent *content;

	(void)scripting;
	(void)args;
	content = require_content(user_data, "lf.bigcontent.nodes", n_args, 0, 0, error);
	if (content == NULL)
		return FALSE;
	ids = lf_content_ledger_list_nodes(lf_big_content_get_ledger(content));
	text = join_ids(ids);
	lf_script_return_string(return_value, text);
	return TRUE;
}

BC_HOST(host_unlock)
{
	const gchar *id;
	LfBigContent *content;

	(void)scripting;
	content = require_content(user_data, "lf.bigcontent.unlock", n_args, 1, 1, error);
	id = content != NULL ? lf_script_require_string("lf.bigcontent.unlock", args, 0, error) : NULL;
	if (id == NULL || !lf_big_content_unlock(content, id, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

BC_HOST(host_refund)
{
	const gchar *id;
	LfBigContent *content;

	(void)scripting;
	content = require_content(user_data, "lf.bigcontent.refund", n_args, 1, 1, error);
	id = content != NULL ? lf_script_require_string("lf.bigcontent.refund", args, 0, error) : NULL;
	if (id == NULL || !lf_content_ledger_refund_node(lf_big_content_get_ledger(content), id, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

BC_HOST(host_respec)
{
	LfBigContent *content;

	(void)scripting;
	(void)args;
	content = require_content(user_data, "lf.bigcontent.respec", n_args, 0, 0, error);
	if (content == NULL || !lf_big_content_respec(content, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

BC_HOST(host_sigils)
{
	g_autoptr(GPtrArray) ids = NULL;
	LfBigContent *content;
	GString *text;
	guint i;

	(void)scripting;
	(void)args;
	content = require_content(user_data, "lf.bigcontent.sigils", n_args, 0, 0, error);
	if (content == NULL)
		return FALSE;
	ids = lf_content_ledger_list_sigils(lf_big_content_get_ledger(content));
	text = g_string_new(NULL);
	for (i = 0; i < ids->len; i++)
		g_string_append_printf(text, "%s%s:%u", i > 0 ? "," : "", (const gchar *)g_ptr_array_index(ids, i),
		                       lf_content_ledger_get_sigil_count(lf_big_content_get_ledger(content),
		                                                         (const gchar *)g_ptr_array_index(ids, i)));
	lf_script_return_string(return_value, text->str);
	g_string_free(text, TRUE);
	return TRUE;
}

BC_HOST(host_sigil_count)
{
	const gchar *id;
	LfBigContent *content;

	(void)scripting;
	content = require_content(user_data, "lf.bigcontent.sigil_count", n_args, 1, 1, error);
	id = content != NULL ? lf_script_require_string("lf.bigcontent.sigil_count", args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_content_ledger_get_sigil_count(lf_big_content_get_ledger(content), id));
	return TRUE;
}

BC_HOST(host_give_sigil)
{
	const gchar *set;
	const gchar *piece;
	LfBigContent *content;
	gdouble seed;

	(void)scripting;
	content = require_content(user_data, "lf.bigcontent.give_sigil", n_args, 1, 2, error);
	set = content != NULL ? lf_script_require_string("lf.bigcontent.give_sigil", args, 0, error) : NULL;
	if (set == NULL)
		return FALSE;
	seed = 1.0;
	if (has_arg(args, n_args, 1) && !lf_script_require_number("lf.bigcontent.give_sigil", args, 1, &seed, error))
		return FALSE;
	piece = lf_big_content_give_sigil(content, set, (guint64)MAX(seed, 0.0), error);
	if (piece == NULL)
		return FALSE;
	lf_script_return_string(return_value, piece);
	return TRUE;
}

BC_HOST(host_attune)
{
	const gchar *id;
	LfBigContent *content;

	(void)scripting;
	content = require_content(user_data, "lf.bigcontent.attune", n_args, 1, 1, error);
	id = content != NULL ? lf_script_require_string("lf.bigcontent.attune", args, 0, error) : NULL;
	if (id == NULL || !lf_content_ledger_attune(lf_big_content_get_ledger(content), id, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

BC_HOST(host_unattune)
{
	const gchar *id;
	LfBigContent *content;

	(void)scripting;
	content = require_content(user_data, "lf.bigcontent.unattune", n_args, 1, 1, error);
	id = content != NULL ? lf_script_require_string("lf.bigcontent.unattune", args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_content_ledger_unattune(lf_big_content_get_ledger(content), id));
	return TRUE;
}

BC_HOST(host_attuned)
{
	g_autoptr(GPtrArray) ids = NULL;
	g_autofree gchar *text = NULL;
	LfBigContent *content;

	(void)scripting;
	(void)args;
	content = require_content(user_data, "lf.bigcontent.attuned", n_args, 0, 0, error);
	if (content == NULL)
		return FALSE;
	ids = lf_content_ledger_list_attuned(lf_big_content_get_ledger(content));
	text = join_ids(ids);
	lf_script_return_string(return_value, text);
	return TRUE;
}

BC_HOST(host_set_pieces)
{
	const gchar *set;
	LfBigContent *content;

	(void)scripting;
	content = require_content(user_data, "lf.bigcontent.set_pieces", n_args, 1, 1, error);
	set = content != NULL ? lf_script_require_string("lf.bigcontent.set_pieces", args, 0, error) : NULL;
	if (set == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_content_ledger_get_set_pieces(lf_big_content_get_ledger(content), set));
	return TRUE;
}

BC_HOST(host_effect)
{
	const gchar *kind;
	LfBigContent *content;
	gint value;

	(void)scripting;
	content = require_content(user_data, "lf.bigcontent.effect", n_args, 1, 1, error);
	kind = content != NULL ? lf_script_require_string("lf.bigcontent.effect", args, 0, error) : NULL;
	if (kind == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_CONTENT_EFFECT_KIND, kind, &value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.bigcontent.effect: unknown effect kind \"%s\"", kind);
		return FALSE;
	}
	lf_script_return_int(return_value,
	                     (gint64)lf_content_ledger_get_effect(lf_big_content_get_ledger(content),
	                                                          (LfContentEffectKind)value));
	return TRUE;
}

BC_HOST(host_lockout)
{
	const gchar *key;
	LfBigContent *content;

	(void)scripting;
	content = require_content(user_data, "lf.bigcontent.lockout", n_args, 1, 1, error);
	key = content != NULL ? lf_script_require_string("lf.bigcontent.lockout", args, 0, error) : NULL;
	if (key == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_content_ledger_get_lockout(lf_big_content_get_ledger(content), key));
	return TRUE;
}

BC_HOST(host_clears)
{
	const gchar *key;
	LfBigContent *content;

	(void)scripting;
	content = require_content(user_data, "lf.bigcontent.clears", n_args, 1, 1, error);
	key = content != NULL ? lf_script_require_string("lf.bigcontent.clears", args, 0, error) : NULL;
	if (key == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_content_ledger_get_clears(lf_big_content_get_ledger(content), key));
	return TRUE;
}

BC_HOST(host_enter_super)
{
	const gchar *id;
	LfBigContent *content;
	gdouble wing;

	(void)scripting;
	content = require_content(user_data, "lf.bigcontent.enter_super", n_args, 1, 2, error);
	id = content != NULL ? lf_script_require_string("lf.bigcontent.enter_super", args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	wing = 0.0;
	if (has_arg(args, n_args, 1) && !lf_script_require_number("lf.bigcontent.enter_super", args, 1, &wing, error))
		return FALSE;
	if (!lf_big_content_enter_super(content, id, wing >= 0.0 ? (guint)wing : 0, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

BC_HOST(host_super_run)
{
	LfBigContent *content;

	(void)scripting;
	(void)args;
	content = require_content(user_data, "lf.bigcontent.super_run", n_args, 0, 0, error);
	if (content == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_big_content_get_super_run(content, NULL, NULL));
	return TRUE;
}

BC_HOST(host_super_cleared)
{
	LfBigContent *content;
	guint cleared;

	(void)scripting;
	(void)args;
	content = require_content(user_data, "lf.bigcontent.super_cleared", n_args, 0, 0, error);
	if (content == NULL)
		return FALSE;
	cleared = 0;
	(void)lf_big_content_get_super_run(content, &cleared, NULL);
	lf_script_return_int(return_value, (gint64)cleared);
	return TRUE;
}

BC_HOST(host_keeper)
{
	LfBigContent *content;
	guint64 keeper;

	(void)scripting;
	(void)args;
	content = require_content(user_data, "lf.bigcontent.keeper", n_args, 0, 0, error);
	if (content == NULL)
		return FALSE;
	keeper = lf_big_content_get_keeper(content);
	if (keeper != 0)
		lf_script_return_load_id(return_value, keeper);
	return TRUE;
}

BC_HOST(host_abandon_super)
{
	LfBigContent *content;

	(void)scripting;
	(void)args;
	content = require_content(user_data, "lf.bigcontent.abandon_super", n_args, 0, 0, error);
	if (content == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_big_content_abandon_super(content));
	return TRUE;
}

BC_HOST(host_open_elite)
{
	const gchar *id;
	LfBigContent *content;

	(void)scripting;
	content = require_content(user_data, "lf.bigcontent.open_elite", n_args, 1, 1, error);
	id = content != NULL ? lf_script_require_string("lf.bigcontent.open_elite", args, 0, error) : NULL;
	if (id == NULL || !lf_big_content_open_elite_gate(content, id, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

BC_HOST(host_elite_grade)
{
	LfBigContent *content;

	(void)scripting;
	(void)args;
	content = require_content(user_data, "lf.bigcontent.elite_grade", n_args, 0, 0, error);
	if (content == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_big_content_get_elite_grade(content));
	return TRUE;
}

BC_HOST(host_elite_next)
{
	const gchar *id;
	LfBigContent *content;

	(void)scripting;
	content = require_content(user_data, "lf.bigcontent.elite_next", n_args, 1, 1, error);
	id = content != NULL ? lf_script_require_string("lf.bigcontent.elite_next", args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_big_content_get_elite_next_opening(content, id));
	return TRUE;
}

BC_HOST(host_summon_serpent)
{
	const gchar *id;
	LfBigContent *content;

	(void)scripting;
	content = require_content(user_data, "lf.bigcontent.summon_serpent", n_args, 1, 1, error);
	id = content != NULL ? lf_script_require_string("lf.bigcontent.summon_serpent", args, 0, error) : NULL;
	if (id == NULL || !lf_big_content_summon_serpent(content, id, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

BC_HOST(host_serpent)
{
	LfBigContent *content;
	LfSerpentFight *serpent;

	(void)scripting;
	(void)args;
	content = require_content(user_data, "lf.bigcontent.serpent", n_args, 0, 0, error);
	if (content == NULL)
		return FALSE;
	serpent = lf_big_content_get_serpent(content);
	if (serpent != NULL)
		lf_script_return_string(return_value, lf_serpent_fight_get_id(serpent));
	return TRUE;
}

BC_HOST(host_serpent_health)
{
	LfBigContent *content;
	LfSerpentFight *serpent;

	(void)scripting;
	(void)args;
	content = require_content(user_data, "lf.bigcontent.serpent_health", n_args, 0, 0, error);
	if (content == NULL)
		return FALSE;
	serpent = lf_big_content_get_serpent(content);
	lf_script_return_int(return_value, serpent != NULL ? (gint64)lf_serpent_fight_get_health(serpent) : 0);
	return TRUE;
}

BC_HOST(host_serpent_max_health)
{
	LfBigContent *content;
	LfSerpentFight *serpent;

	(void)scripting;
	(void)args;
	content = require_content(user_data, "lf.bigcontent.serpent_max_health", n_args, 0, 0, error);
	if (content == NULL)
		return FALSE;
	serpent = lf_big_content_get_serpent(content);
	lf_script_return_int(return_value, serpent != NULL ? (gint64)lf_serpent_fight_get_max_health(serpent) : 0);
	return TRUE;
}

BC_HOST(host_serpent_phase)
{
	LfBigContent *content;
	LfSerpentFight *serpent;

	(void)scripting;
	(void)args;
	content = require_content(user_data, "lf.bigcontent.serpent_phase", n_args, 0, 0, error);
	if (content == NULL)
		return FALSE;
	serpent = lf_big_content_get_serpent(content);
	if (serpent != NULL)
		lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_SERPENT_PHASE,
		                                                      (gint)lf_serpent_fight_get_phase(serpent)));
	return TRUE;
}

BC_HOST(host_serpent_position)
{
	g_autofree gchar *text = NULL;
	LfBigContent *content;
	LfSerpentFight *serpent;
	gdouble x;
	gdouble z;

	(void)scripting;
	(void)args;
	content = require_content(user_data, "lf.bigcontent.serpent_position", n_args, 0, 0, error);
	if (content == NULL)
		return FALSE;
	serpent = lf_big_content_get_serpent(content);
	if (serpent == NULL)
		return TRUE;
	/* Daggerfall world units, as lf.sea.world() and lf.sea.place_of() give them */
	lf_serpent_fight_get_position(serpent, &x, &z);
	text = g_strdup_printf("%.1f,%.1f", x, z);
	lf_script_return_string(return_value, text);
	return TRUE;
}

BC_HOST(host_harpoon)
{
	LfBigContent *content;
	guint dealt;

	(void)scripting;
	(void)args;
	content = require_content(user_data, "lf.bigcontent.harpoon", n_args, 0, 0, error);
	if (content == NULL)
		return FALSE;
	dealt = lf_big_content_harpoon(content, error);
	if (dealt == 0 && error != NULL && *error != NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)dealt);
	return TRUE;
}

BC_HOST(host_update)
{
	LfBigContent *content;
	gdouble seconds;

	(void)scripting;
	content = require_content(user_data, "lf.bigcontent.update", n_args, 0, 1, error);
	if (content == NULL)
		return FALSE;
	seconds = 0.0;
	if (has_arg(args, n_args, 0) && !lf_script_require_number("lf.bigcontent.update", args, 0, &seconds, error))
		return FALSE;
	lf_big_content_update(content, seconds);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

BC_HOST(host_announcement)
{
	LfBigContent *content;

	(void)scripting;
	(void)args;
	content = require_content(user_data, "lf.bigcontent.announcement", n_args, 0, 0, error);
	if (content == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_big_content_get_last_announcement(content));
	return TRUE;
}

BC_HOST(host_documents)
{
	LfBigContent *content;

	(void)scripting;
	(void)args;
	content = require_content(user_data, "lf.bigcontent.documents", n_args, 0, 0, error);
	if (content == NULL)
		return FALSE;
	lf_script_return_int(return_value,
	                     (gint64)lf_content_catalogue_get_document_count(lf_big_content_get_catalogue(content)));
	return TRUE;
}

BC_HOST(host_realm_serpent)
{
	g_autofree gchar *name = NULL;
	LfBigContent *content;

	(void)scripting;
	(void)args;
	content = require_content(user_data, "lf.bigcontent.realm_serpent", n_args, 0, 0, error);
	if (content == NULL)
		return FALSE;
	(void)lf_big_content_get_realm_serpent(content, NULL, &name, NULL, NULL, NULL, NULL);
	lf_script_return_string(return_value, name);
	return TRUE;
}

const LfHostFunction lf_script_api_bigcontent_functions[] = {
	{ "lf_bigcontent_enabled", host_enabled },
	{ "lf_bigcontent_party_size", host_party_size },
	{ "lf_bigcontent_points", host_points },
	{ "lf_bigcontent_points_earned", host_points_earned },
	{ "lf_bigcontent_add_points", host_add_points },
	{ "lf_bigcontent_nodes", host_nodes },
	{ "lf_bigcontent_unlock", host_unlock },
	{ "lf_bigcontent_refund", host_refund },
	{ "lf_bigcontent_respec", host_respec },
	{ "lf_bigcontent_sigils", host_sigils },
	{ "lf_bigcontent_sigil_count", host_sigil_count },
	{ "lf_bigcontent_give_sigil", host_give_sigil },
	{ "lf_bigcontent_attune", host_attune },
	{ "lf_bigcontent_unattune", host_unattune },
	{ "lf_bigcontent_attuned", host_attuned },
	{ "lf_bigcontent_set_pieces", host_set_pieces },
	{ "lf_bigcontent_effect", host_effect },
	{ "lf_bigcontent_lockout", host_lockout },
	{ "lf_bigcontent_clears", host_clears },
	{ "lf_bigcontent_enter_super", host_enter_super },
	{ "lf_bigcontent_super_run", host_super_run },
	{ "lf_bigcontent_super_cleared", host_super_cleared },
	{ "lf_bigcontent_keeper", host_keeper },
	{ "lf_bigcontent_abandon_super", host_abandon_super },
	{ "lf_bigcontent_open_elite", host_open_elite },
	{ "lf_bigcontent_elite_grade", host_elite_grade },
	{ "lf_bigcontent_elite_next", host_elite_next },
	{ "lf_bigcontent_summon_serpent", host_summon_serpent },
	{ "lf_bigcontent_serpent", host_serpent },
	{ "lf_bigcontent_serpent_health", host_serpent_health },
	{ "lf_bigcontent_serpent_max_health", host_serpent_max_health },
	{ "lf_bigcontent_serpent_phase", host_serpent_phase },
	{ "lf_bigcontent_serpent_position", host_serpent_position },
	{ "lf_bigcontent_harpoon", host_harpoon },
	{ "lf_bigcontent_update", host_update },
	{ "lf_bigcontent_announcement", host_announcement },
	{ "lf_bigcontent_documents", host_documents },
	{ "lf_bigcontent_realm_serpent", host_realm_serpent },
	{ NULL, NULL }
};
