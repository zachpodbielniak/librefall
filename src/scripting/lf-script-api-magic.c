/*
 * lf-script-api-magic.c - lf.magic.*: spells, casting, live effects, scripted effects
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M5 contract, U5.0; owned by
 * U5.3, which added the casting functions), bound as the nested table lf.magic
 * and as the flat names lf_magic_*.  Every function acts on the player
 * of the session the API learnt from world-ready (or the mod host):
 *
 *   active_effects() -> string      keys of the live effects, comma
 *                                   separated, in assignment order
 *   effect_count() -> int           live effects
 *   has_effect(key) -> bool         a live effect has the key
 *   spell_count() -> int            spells in the spellbook
 *   spell_name(index) -> string     the name of spell index (0 based),
 *                                   nil past the end
 *   spell_effect(spell, index) -> string | nil
 *                                   effect index (0 based) of a spellbook
 *                                   spell (name or index) as "key,target,
 *                                   duration base,plus,per level,chance
 *                                   base,plus,per level,magnitude base
 *                                   min,max,plus min,max,per level"; nil
 *                                   past the last effect
 *   learn(spell_id) -> int          adds a SPELLS.STD spell to the
 *                                   spellbook; its index
 *   cast(spell[, animate]) -> bool  readies a spellbook spell (name, or
 *                                   index) and casts it; false when the
 *                                   game refused (spell points, silence,
 *                                   a spell-cast veto, no touch target).
 *                                   The cast animation is skipped and the
 *                                   spell released at once unless animate
 *                                   is true (then casting() is true until
 *                                   it ends; the spell leaves on its
 *                                   release frame)
 *   cast_standard(spell_id[, animate]) -> bool
 *                                   the same with a SPELLS.STD spell
 *   casting() -> bool               the player's cast animation plays
 *   missiles() -> int               missiles in flight or showing their
 *                                   impact
 *   missile_position(index) -> string | nil
 *                                   "x,y,z": engine position of a
 *                                   missile (0 based), nil past the end
 *   missile_impacted(index) -> bool a missile hit something (or burst)
 *   ready_spell() -> string         the ready spell's name, nil for none
 *   abort() -> true                 forgets the ready spell
 *   magicka() -> int                current spell points
 *   max_magicka() -> int            maximum spell points
 *   run_rounds(n) -> true           n magic rounds at once
 *   register_effect(key, group, subgroup[, options]) -> true
 *                                   registers a scripted effect (owned by
 *                                   the script's mod); options is a comma
 *                                   separated list of "duration", "chance",
 *                                   "magnitude", "no-icon", target nicks
 *                                   ("caster", "touch", ...), element
 *                                   nicks ("fire", ...), a school skill
 *                                   nick ("destruction" .. "mysticism")
 *                                   and stations ("spellmaker",
 *                                   "potion-maker", "item-maker"); the
 *                                   script implements it in
 *                                   effect-started / effect-round /
 *                                   effect-ended handlers on its key
 *
 * M5 integration added the choices and the magic items:
 *
 *   choice_key() -> string | nil    the key of the player's effect that
 *                                   waits for a choice (Create Item,
 *                                   Dispel Magic, Teleport, Identify)
 *   choice_count() -> int           its choices (0 without one)
 *   choice_label(index) -> string | nil
 *                                   the label of a choice (0 based)
 *   choose(index) -> bool           answers it; -1 cancels; false when
 *                                   the game refused
 *   recipes() -> string             the registered potion recipe keys,
 *                                   comma separated
 *   give_potion(recipe_key[, stack]) -> uid
 *                                   puts potions into the inventory
 *   give_magic_item(template) -> uid
 *                                   a MAGIC.DEF item (template index)
 *   give_artifact(name) -> uid      a MAGIC.DEF artifact by name
 *   use_item(uid) -> bool           drinks a potion or uses an enchanted
 *                                   item (the use magic item window's
 *                                   action); false when refused
 *
 * Bad arguments and a missing session raise script errors.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"
#include "combat/lf-casting-private.h"

#include <string.h>

/* the session's player, or LF_ERROR_UNSUPPORTED without one */
static LfPlayer *
require_player(
	gpointer      user_data,
	const gchar  *name,
	LfSession   **out_session,
	GError      **error
){
	LfSession *session;
	LfPlayer *player;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	player = lf_session_get_player(session);
	if (player == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session has no player", name);
		return NULL;
	}
	if (out_session != NULL)
		*out_session = session;
	return player;
}

static LfEffectManager *
player_effects(LfPlayer *player)
{
	return lf_entity_get_effects(LF_ENTITY(player));
}

/* lf.magic.active_effects() -> string */
static gboolean
host_magic_active_effects(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GString) keys = NULL;
	LfEffectManager *manager;
	LfPlayer *player;
	guint b;
	guint e;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.magic.active_effects", n_args, 0, 0, error))
		return FALSE;
	player = require_player(user_data, "lf.magic.active_effects", NULL, error);
	if (player == NULL)
		return FALSE;
	manager = player_effects(player);
	keys = g_string_new(NULL);
	for (b = 0; b < lf_effect_manager_get_bundle_count(manager); b++) {
		LfLiveBundle *bundle;

		bundle = lf_effect_manager_get_bundle(manager, b);
		for (e = 0; e < lf_live_bundle_get_effect_count(bundle); e++) {
			if (keys->len > 0)
				g_string_append_c(keys, ',');
			g_string_append(keys, lf_effect_get_key(lf_live_bundle_get_effect(bundle, e)));
		}
	}
	lf_script_return_string(return_value, keys->str);
	return TRUE;
}

/* lf.magic.effect_count() -> int */
static gboolean
host_magic_effect_count(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfPlayer *player;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.magic.effect_count", n_args, 0, 0, error))
		return FALSE;
	player = require_player(user_data, "lf.magic.effect_count", NULL, error);
	if (player == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_effect_manager_get_effect_count(player_effects(player)));
	return TRUE;
}

/* lf.magic.has_effect(key) -> bool */
static gboolean
host_magic_has_effect(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	const gchar *key;
	LfPlayer *player;

	(void)scripting;
	if (!lf_script_check_arity("lf.magic.has_effect", n_args, 1, 1, error))
		return FALSE;
	key = lf_script_require_string("lf.magic.has_effect", args, 0, error);
	if (key == NULL)
		return FALSE;
	player = require_player(user_data, "lf.magic.has_effect", NULL, error);
	if (player == NULL)
		return FALSE;
	lf_script_return_boolean(return_value,
	                         lf_effect_manager_has_effect(player_effects(player), key));
	return TRUE;
}

/* lf.magic.spell_count() -> int */
static gboolean
host_magic_spell_count(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfPlayer *player;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.magic.spell_count", n_args, 0, 0, error))
		return FALSE;
	player = require_player(user_data, "lf.magic.spell_count", NULL, error);
	if (player == NULL)
		return FALSE;
	lf_script_return_int(return_value,
	                     lf_spellbook_get_count(lf_entity_get_spellbook(LF_ENTITY(player))));
	return TRUE;
}

/* lf.magic.spell_name(index) -> string|nil */
static gboolean
host_magic_spell_name(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEffectBundleSettings *spell;
	LfPlayer *player;
	gdouble index;

	(void)scripting;
	if (!lf_script_check_arity("lf.magic.spell_name", n_args, 1, 1, error) ||
	    !lf_script_require_number("lf.magic.spell_name", args, 0, &index, error))
		return FALSE;
	player = require_player(user_data, "lf.magic.spell_name", NULL, error);
	if (player == NULL)
		return FALSE;
	spell = index >= 0.0 ? lf_spellbook_get_spell(lf_entity_get_spellbook(LF_ENTITY(player)),
	                                              (guint)index) : NULL;
	lf_script_return_string(return_value, spell != NULL ? (spell->name != NULL ? spell->name : "")
	                                                    : NULL);
	return TRUE;
}

/* lf.magic.learn(spell_id) -> int */
static gboolean
host_magic_learn(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfEffectBundleSettings) spell = NULL;
	LfSpellbook *book;
	LfSession *session;
	LfPlayer *player;
	gdouble id;

	(void)scripting;
	if (!lf_script_check_arity("lf.magic.learn", n_args, 1, 1, error) ||
	    !lf_script_require_number("lf.magic.learn", args, 0, &id, error))
		return FALSE;
	player = require_player(user_data, "lf.magic.learn", &session, error);
	if (player == NULL)
		return FALSE;
	spell = lf_effect_registry_classic_spell_settings(
		lf_magic_get_registry(lf_session_get_magic(session)), (gint)id, error);
	if (spell == NULL)
		return FALSE;
	book = lf_entity_get_spellbook(LF_ENTITY(player));
	lf_spellbook_add_spell(book, spell);
	lf_script_return_int(return_value, (gint64)lf_spellbook_get_count(book) - 1);
	return TRUE;
}

/*
 * readies @spell and casts it; a refusal is FALSE without error.  Without
 * @animate the player's cast animation runs to its end at once (scripts
 * see the spell's effect right away).
 */
static gboolean
cast_settings(
	LfSession              *session,
	LfPlayer               *player,
	LfEffectBundleSettings *spell,
	gboolean                animate
){
	g_autoptr(GError) refused = NULL;
	LfEffectManager *manager;
	LfSpellCast *caster;

	manager = player_effects(player);
	if (!lf_effect_manager_set_ready_spell(manager, spell, FALSE, &refused) ||
	    !lf_effect_manager_cast_ready_spell(manager, &refused)) {
		g_debug("lf.magic.cast: %s", refused->message);
		return FALSE;
	}
	caster = session != NULL ? lf_session_get_spell_cast(session) : NULL;
	if (!animate && caster != NULL)
		lf_spell_cast_finish_private(caster);
	return TRUE;
}

/* the optional second argument of cast() and cast_standard() */
static gboolean
animate_argument(
	guint         n_args,
	const GValue *args
){
	return n_args > 1 && lf_script_value_is_truthy(&args[1]);
}

/*
 * The spellbook spell a script names: a name (case-insensitive) or a
 * zero-based index.  Raises LF_ERROR_INVALID_DATA for another argument
 * and LF_ERROR_NOT_FOUND for a spell the book lacks; the spell is owned
 * by the book.
 */
static LfEffectBundleSettings *
require_book_spell(
	LfSpellbook   *book,
	const GValue  *arg,
	const gchar   *name,
	GError       **error
){
	LfEffectBundleSettings *spell;
	const gchar *spell_name;
	gint64 index;

	spell_name = lf_script_value_get_string(arg);
	if (spell_name != NULL) {
		gint found;

		found = lf_spellbook_find(book, spell_name);
		spell = found >= 0 ? lf_spellbook_get_spell(book, (guint)found) : NULL;
	} else if (lf_script_value_get_int64(arg, &index) && index >= 0) {
		spell = lf_spellbook_get_spell(book, (guint)index);
	} else {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: expected a spell name or index", name);
		return NULL;
	}
	if (spell == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s: the spellbook has no such spell", name);
	return spell;
}

/* lf.magic.cast(spell) -> bool */
static gboolean
host_magic_cast(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEffectBundleSettings *spell;
	LfSession *session;
	LfPlayer *player;

	(void)scripting;
	if (!lf_script_check_arity("lf.magic.cast", n_args, 1, 2, error))
		return FALSE;
	session = NULL;
	player = require_player(user_data, "lf.magic.cast", &session, error);
	if (player == NULL)
		return FALSE;
	spell = require_book_spell(lf_entity_get_spellbook(LF_ENTITY(player)), &args[0],
	                           "lf.magic.cast", error);
	if (spell == NULL)
		return FALSE;
	lf_script_return_boolean(return_value,
	                         cast_settings(session, player, spell, animate_argument(n_args, args)));
	return TRUE;
}

/*
 * lf.magic.spell_effect(spell, i) -> string | nil
 *
 * Effect i (zero based) of a spellbook spell as
 * "key,target,duration base,duration plus,duration per level,chance base,
 * chance plus,chance per level,magnitude base min,magnitude base max,
 * magnitude plus min,magnitude plus max,magnitude per level" with the
 * bundle's target nick; nil past the last effect.  Lets a script check
 * the spell point cost against DFU's formula without the engine's own
 * cost code.
 */
static gboolean
host_magic_spell_effect(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	LfEffectBundleSettings *spell;
	const LfEffectEntry *entry;
	const LfEffectSettings *s;
	const gchar *target;
	LfPlayer *player;
	gdouble index;

	(void)scripting;
	if (!lf_script_check_arity("lf.magic.spell_effect", n_args, 2, 2, error) ||
	    !lf_script_require_number("lf.magic.spell_effect", args, 1, &index, error))
		return FALSE;
	player = require_player(user_data, "lf.magic.spell_effect", NULL, error);
	if (player == NULL)
		return FALSE;
	spell = require_book_spell(lf_entity_get_spellbook(LF_ENTITY(player)), &args[0],
	                           "lf.magic.spell_effect", error);
	if (spell == NULL)
		return FALSE;
	if (index < 0.0 || index >= (gdouble)spell->effects->len) {
		lf_script_return_string(return_value, NULL);
		return TRUE;
	}

	entry = (const LfEffectEntry *)g_ptr_array_index(spell->effects, (guint)index);
	s = &entry->settings;
	target = lf_enum_to_nick(LF_TYPE_EFFECT_TARGET, (gint)spell->target);
	text = g_strdup_printf("%s,%s,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d",
	                       entry->key != NULL ? entry->key : "",
	                       target != NULL ? target : "",
	                       s->duration_base, s->duration_plus, s->duration_per_level,
	                       s->chance_base, s->chance_plus, s->chance_per_level,
	                       s->magnitude_base_min, s->magnitude_base_max,
	                       s->magnitude_plus_min, s->magnitude_plus_max,
	                       s->magnitude_per_level);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.magic.cast_standard(spell_id[, animate]) -> bool */
static gboolean
host_magic_cast_standard(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfEffectBundleSettings) spell = NULL;
	LfSession *session;
	LfPlayer *player;
	gdouble id;

	(void)scripting;
	if (!lf_script_check_arity("lf.magic.cast_standard", n_args, 1, 2, error) ||
	    !lf_script_require_number("lf.magic.cast_standard", args, 0, &id, error))
		return FALSE;
	player = require_player(user_data, "lf.magic.cast_standard", &session, error);
	if (player == NULL)
		return FALSE;
	spell = lf_effect_registry_classic_spell_settings(
		lf_magic_get_registry(lf_session_get_magic(session)), (gint)id, error);
	if (spell == NULL)
		return FALSE;
	lf_script_return_boolean(return_value,
	                         cast_settings(session, player, spell, animate_argument(n_args, args)));
	return TRUE;
}

/* the session's caster, or a script error */
static LfSpellCast *
require_spell_cast(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;
	LfSpellCast *caster;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	caster = lf_session_get_spell_cast(session);
	if (caster == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session casts no spells",
		            name);
	return caster;
}

/* lf.magic.casting() -> bool */
static gboolean
host_magic_casting(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSpellCast *caster;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.magic.casting", n_args, 0, 0, error))
		return FALSE;
	caster = require_spell_cast(user_data, "lf.magic.casting", error);
	if (caster == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_spell_cast_is_casting(caster));
	return TRUE;
}

/* lf.magic.missiles() -> int */
static gboolean
host_magic_missiles(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSpellCast *caster;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.magic.missiles", n_args, 0, 0, error))
		return FALSE;
	caster = require_spell_cast(user_data, "lf.magic.missiles", error);
	if (caster == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_spell_cast_get_missile_count(caster));
	return TRUE;
}

/* the missile of the first argument, NULL past the end */
static gboolean
argument_missile(
	gpointer       user_data,
	const gchar   *name,
	guint          n_args,
	const GValue  *args,
	LfMissile    **out,
	GError       **error
){
	LfSpellCast *caster;
	gdouble index;

	if (!lf_script_check_arity(name, n_args, 1, 1, error) ||
	    !lf_script_require_number(name, args, 0, &index, error))
		return FALSE;
	caster = require_spell_cast(user_data, name, error);
	if (caster == NULL)
		return FALSE;
	*out = index >= 0.0 ? lf_spell_cast_get_missile(caster, (guint)index) : NULL;
	return TRUE;
}

/* lf.magic.missile_position(index) -> "x,y,z" | nil */
static gboolean
host_magic_missile_position(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	LfMissile *missile;
	gfloat position[3];

	(void)scripting;
	missile = NULL;
	if (!argument_missile(user_data, "lf.magic.missile_position", n_args, args, &missile, error))
		return FALSE;
	if (missile == NULL)
		return TRUE;
	lf_missile_get_position(missile, position);
	text = g_strdup_printf("%.3f,%.3f,%.3f", (gdouble)position[0], (gdouble)position[1],
	                       (gdouble)position[2]);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.magic.missile_impacted(index) -> bool */
static gboolean
host_magic_missile_impacted(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMissile *missile;

	(void)scripting;
	missile = NULL;
	if (!argument_missile(user_data, "lf.magic.missile_impacted", n_args, args, &missile, error))
		return FALSE;
	lf_script_return_boolean(return_value, missile != NULL && lf_missile_has_impacted(missile));
	return TRUE;
}

/* lf.magic.ready_spell() -> string|nil */
static gboolean
host_magic_ready_spell(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEffectBundle *ready;
	LfPlayer *player;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.magic.ready_spell", n_args, 0, 0, error))
		return FALSE;
	player = require_player(user_data, "lf.magic.ready_spell", NULL, error);
	if (player == NULL)
		return FALSE;
	ready = lf_effect_manager_get_ready_spell(player_effects(player));
	if (ready == NULL) {
		lf_script_return_string(return_value, NULL);
		return TRUE;
	}
	lf_script_return_string(return_value, lf_effect_bundle_get_settings(ready)->name != NULL
	                                      ? lf_effect_bundle_get_settings(ready)->name : "");
	return TRUE;
}

/* lf.magic.abort() -> true */
static gboolean
host_magic_abort(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfPlayer *player;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.magic.abort", n_args, 0, 0, error))
		return FALSE;
	player = require_player(user_data, "lf.magic.abort", NULL, error);
	if (player == NULL)
		return FALSE;
	lf_effect_manager_abort_ready_spell(player_effects(player));
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.magic.magicka() -> int */
static gboolean
host_magic_magicka(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfPlayer *player;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.magic.magicka", n_args, 0, 0, error))
		return FALSE;
	player = require_player(user_data, "lf.magic.magicka", NULL, error);
	if (player == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_entity_get_magicka(LF_ENTITY(player)));
	return TRUE;
}

/* lf.magic.max_magicka() -> int */
static gboolean
host_magic_max_magicka(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfPlayer *player;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.magic.max_magicka", n_args, 0, 0, error))
		return FALSE;
	player = require_player(user_data, "lf.magic.max_magicka", NULL, error);
	if (player == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_entity_get_max_magicka(LF_ENTITY(player)));
	return TRUE;
}

/* lf.magic.run_rounds(n) -> true */
static gboolean
host_magic_run_rounds(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gdouble rounds;

	(void)scripting;
	if (!lf_script_check_arity("lf.magic.run_rounds", n_args, 1, 1, error) ||
	    !lf_script_require_number("lf.magic.run_rounds", args, 0, &rounds, error))
		return FALSE;
	if (rounds < 0.0 || rounds > (gdouble)LF_MAGIC_MAX_CATCHUP_ROUNDS) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.magic.run_rounds: 0 .. %d rounds", LF_MAGIC_MAX_CATCHUP_ROUNDS);
		return FALSE;
	}
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.magic.run_rounds",
	                                        error);
	if (session == NULL)
		return FALSE;
	lf_magic_run_rounds(lf_session_get_magic(session), session, (guint)rounds);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* applies one register_effect option token; FALSE for an unknown one */
static gboolean
apply_option(
	LfEffectProperties *props,
	const gchar        *token,
	gboolean           *targets_set,
	gboolean           *elements_set
){
	gint value;

	if (strcmp(token, "duration") == 0) {
		props->support_duration = TRUE;
		return TRUE;
	}
	if (strcmp(token, "chance") == 0) {
		props->support_chance = TRUE;
		return TRUE;
	}
	if (strcmp(token, "magnitude") == 0) {
		props->support_magnitude = TRUE;
		return TRUE;
	}
	if (strcmp(token, "no-icon") == 0) {
		props->show_spell_icon = FALSE;
		return TRUE;
	}
	if (lf_enum_from_nick(LF_TYPE_EFFECT_TARGET, token, &value) && value != 0) {
		props->allowed_targets = (*targets_set ? props->allowed_targets : 0) | (guint)value;
		*targets_set = TRUE;
		return TRUE;
	}
	if (lf_enum_from_nick(LF_TYPE_EFFECT_ELEMENT, token, &value) && value != 0) {
		props->allowed_elements = (*elements_set ? props->allowed_elements : 0) | (guint)value;
		*elements_set = TRUE;
		return TRUE;
	}
	if (lf_enum_from_nick(LF_TYPE_MAGIC_STATION, token, &value) && value != 0) {
		props->allowed_stations |= (guint)value;
		return TRUE;
	}
	if (lf_enum_from_nick(LF_TYPE_SKILL, token, &value) && value >= LF_SKILL_DESTRUCTION &&
	    value <= LF_SKILL_MYSTICISM) {
		props->magic_skill = (LfSkill)value;
		return TRUE;
	}
	return FALSE;
}

/* lf.magic.register_effect(key, group, subgroup[, options]) -> true */
static gboolean
host_magic_register_effect(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfEffectProperties) props = NULL;
	g_auto(GStrv) tokens = NULL;
	LfScriptApi *api;
	LfSession *session;
	const gchar *key;
	const gchar *group;
	const gchar *subgroup;
	const gchar *options;
	gboolean targets_set;
	gboolean elements_set;
	guint i;

	(void)scripting;
	if (!lf_script_check_arity("lf.magic.register_effect", n_args, 3, 4, error))
		return FALSE;
	key = lf_script_require_string("lf.magic.register_effect", args, 0, error);
	if (key == NULL)
		return FALSE;
	group = lf_script_require_string("lf.magic.register_effect", args, 1, error);
	if (group == NULL)
		return FALSE;
	subgroup = lf_script_require_string("lf.magic.register_effect", args, 2, error);
	if (subgroup == NULL)
		return FALSE;
	options = n_args > 3 ? lf_script_value_get_string(&args[3]) : NULL;

	props = lf_effect_properties_new(key);
	lf_effect_properties_set_names(props, group[0] != '\0' ? group : NULL,
	                               subgroup[0] != '\0' ? subgroup : NULL);
	targets_set = FALSE;
	elements_set = FALSE;
	tokens = g_strsplit(options != NULL ? options : "", ",", -1);
	for (i = 0; tokens[i] != NULL; i++) {
		gchar *token;

		token = g_strstrip(tokens[i]);
		if (token[0] == '\0')
			continue;
		if (!apply_option(props, token, &targets_set, &elements_set)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "lf.magic.register_effect: unknown option \"%s\"", token);
			return FALSE;
		}
	}

	api = LF_SCRIPT_API(user_data);
	session = lf_script_api_require_session(api, "lf.magic.register_effect", error);
	if (session == NULL)
		return FALSE;
	if (!lf_effect_registry_register_scripted(lf_magic_get_registry(lf_session_get_magic(session)),
	                                          props, api->owner, FALSE, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* --- M5 integration: effect choices --- */

/* the player's effect waiting for a choice, NULL for none */
static LfEffect *
pending_choice(
	gpointer      user_data,
	const gchar  *name,
	GError      **error,
	gboolean     *ok
){
	LfPlayer *player;

	player = require_player(user_data, name, NULL, error);
	*ok = player != NULL;
	if (player == NULL)
		return NULL;
	return lf_effects_find_choice(player_effects(player));
}

/* lf.magic.choice_key() -> string | nil */
static gboolean
host_magic_choice_key(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEffect *effect;
	gboolean ok;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.magic.choice_key", n_args, 0, 0, error))
		return FALSE;
	effect = pending_choice(user_data, "lf.magic.choice_key", error, &ok);
	if (!ok)
		return FALSE;
	if (effect != NULL)
		lf_script_return_string(return_value, lf_effect_get_key(effect));
	return TRUE;
}

/* lf.magic.choice_count() -> int */
static gboolean
host_magic_choice_count(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEffect *effect;
	gboolean ok;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.magic.choice_count", n_args, 0, 0, error))
		return FALSE;
	effect = pending_choice(user_data, "lf.magic.choice_count", error, &ok);
	if (!ok)
		return FALSE;
	lf_script_return_int(return_value,
	                     effect != NULL ? (gint64)lf_effects_get_choice_count(effect) : 0);
	return TRUE;
}

/* lf.magic.choice_label(index) -> string | nil */
static gboolean
host_magic_choice_label(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *label = NULL;
	LfEffect *effect;
	gboolean ok;
	gint64 index;

	(void)scripting;
	if (!lf_script_check_arity("lf.magic.choice_label", n_args, 1, 1, error))
		return FALSE;
	if (!lf_script_value_get_int64(&args[0], &index)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.magic.choice_label: argument 1 must be an integer");
		return FALSE;
	}
	effect = pending_choice(user_data, "lf.magic.choice_label", error, &ok);
	if (!ok)
		return FALSE;
	if (effect != NULL && index >= 0 && index < (gint64)lf_effects_get_choice_count(effect))
		label = lf_effects_get_choice_label(effect, (guint)index);
	if (label != NULL)
		lf_script_return_string(return_value, label);
	return TRUE;
}

/* lf.magic.choose(index) -> bool */
static gboolean
host_magic_choose(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) refused = NULL;
	LfEffect *effect;
	gboolean ok;
	gint64 index;

	(void)scripting;
	if (!lf_script_check_arity("lf.magic.choose", n_args, 1, 1, error))
		return FALSE;
	if (!lf_script_value_get_int64(&args[0], &index) || index < -1 || index > G_MAXINT) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.magic.choose: argument 1 must be an integer >= -1");
		return FALSE;
	}
	effect = pending_choice(user_data, "lf.magic.choose", error, &ok);
	if (!ok)
		return FALSE;
	if (effect == NULL) {
		lf_script_return_boolean(return_value, FALSE);
		return TRUE;
	}
	ok = lf_effects_choose(effect, (gint)index, &refused);
	if (!ok)
		g_message("lf.magic.choose: %s", refused->message);
	lf_script_return_boolean(return_value, ok);
	return TRUE;
}

/* --- M5 integration: potions and magic items --- */

/* lf.magic.recipes() -> string */
static gboolean
host_magic_recipes(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GArray) keys = NULL;
	g_autoptr(GString) text = NULL;
	LfSession *session;
	guint i;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.magic.recipes", n_args, 0, 0, error))
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.magic.recipes", error);
	if (session == NULL)
		return FALSE;
	keys = lf_effect_registry_get_recipe_keys(lf_magic_get_registry(lf_session_get_magic(session)));
	text = g_string_new(NULL);
	for (i = 0; keys != NULL && i < keys->len; i++)
		g_string_append_printf(text, "%s%d", i > 0 ? "," : "", g_array_index(keys, gint, i));
	lf_script_return_string(return_value, text->str);
	return TRUE;
}

/* puts @item (transfer full) into the player's inventory; returns its uid */
static gboolean
give_item(
	LfPlayer  *player,
	LfItem    *item,
	GValue    *return_value
){
	g_autoptr(LfItem) owned = item;
	LfItem *stack;

	stack = lf_item_collection_add(lf_entity_get_items(LF_ENTITY(player)), owned);
	lf_script_return_load_id(return_value, lf_item_get_uid(stack));
	return TRUE;
}

/* lf.magic.give_potion(recipe_key[, stack]) -> uid */
static gboolean
host_magic_give_potion(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfPlayer *player;
	LfItem *item;
	gint64 key;
	gint64 stack;

	(void)scripting;
	if (!lf_script_check_arity("lf.magic.give_potion", n_args, 1, 2, error))
		return FALSE;
	stack = 1;
	if (!lf_script_value_get_int64(&args[0], &key) ||
	    (n_args > 1 && (!lf_script_value_get_int64(&args[1], &stack) || stack < 1 ||
	                    stack > 1000))) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.magic.give_potion: a recipe key and a stack of 1 .. 1000 expected");
		return FALSE;
	}
	player = require_player(user_data, "lf.magic.give_potion", &session, error);
	if (player == NULL)
		return FALSE;
	item = lf_potion_create_item(lf_magic_get_registry(lf_session_get_magic(session)),
	                             lf_session_get_item_templates(session), (gint)key, (gint)stack,
	                             error);
	if (item == NULL)
		return FALSE;
	return give_item(player, item, return_value);
}

/* the session's MAGIC.DEF, or a script error */
static LfMagicDef *
require_magic_def(
	LfSession    *session,
	const gchar  *name,
	GError      **error
){
	LfMagicDef *magic_def;

	magic_def = lf_magic_get_magic_def(lf_session_get_magic(session));
	if (magic_def == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: MAGIC.DEF is not loaded", name);
	return magic_def;
}

/* lf.magic.give_magic_item(template) -> uid */
static gboolean
host_magic_give_magic_item(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfPlayer *player;
	LfMagicDef *magic_def;
	LfItem *item;
	gint64 index;

	(void)scripting;
	if (!lf_script_check_arity("lf.magic.give_magic_item", n_args, 1, 1, error))
		return FALSE;
	if (!lf_script_value_get_int64(&args[0], &index) || index < 0 || index > G_MAXINT) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.magic.give_magic_item: argument 1 must be a template index");
		return FALSE;
	}
	player = require_player(user_data, "lf.magic.give_magic_item", &session, error);
	if (player == NULL)
		return FALSE;
	magic_def = require_magic_def(session, "lf.magic.give_magic_item", error);
	if (magic_def == NULL)
		return FALSE;
	item = lf_magic_items_create(magic_def, (guint)index, lf_session_get_item_templates(session),
	                             lf_entity_get_level(LF_ENTITY(player)),
	                             lf_session_get_random(session), error);
	if (item == NULL)
		return FALSE;
	return give_item(player, item, return_value);
}

/* lf.magic.give_artifact(name) -> uid */
static gboolean
host_magic_give_artifact(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfPlayer *player;
	LfMagicDef *magic_def;
	LfItem *item;
	const gchar *name;
	gint index;

	(void)scripting;
	if (!lf_script_check_arity("lf.magic.give_artifact", n_args, 1, 1, error))
		return FALSE;
	name = lf_script_require_string("lf.magic.give_artifact", args, 0, error);
	if (name == NULL)
		return FALSE;
	player = require_player(user_data, "lf.magic.give_artifact", &session, error);
	if (player == NULL)
		return FALSE;
	magic_def = require_magic_def(session, "lf.magic.give_artifact", error);
	if (magic_def == NULL)
		return FALSE;
	index = lf_magic_items_find_artifact(magic_def, name);
	if (index < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "lf.magic.give_artifact: no artifact named \"%s\"", name);
		return FALSE;
	}
	item = lf_magic_items_create(magic_def, (guint)index, lf_session_get_item_templates(session),
	                             lf_entity_get_level(LF_ENTITY(player)),
	                             lf_session_get_random(session), error);
	if (item == NULL)
		return FALSE;
	return give_item(player, item, return_value);
}

/* lf.magic.use_item(uid) -> bool */
static gboolean
host_magic_use_item(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) refused = NULL;
	g_autoptr(LfItem) keep = NULL;
	LfItemCollection *items;
	LfPlayer *player;
	LfItem *item;
	guint64 uid;
	gboolean used;

	(void)scripting;
	if (!lf_script_check_arity("lf.magic.use_item", n_args, 1, 1, error))
		return FALSE;
	if (!lf_script_require_load_id("lf.magic.use_item", args, 0, &uid, error))
		return FALSE;
	player = require_player(user_data, "lf.magic.use_item", NULL, error);
	if (player == NULL)
		return FALSE;
	items = lf_entity_get_items(LF_ENTITY(player));
	item = lf_item_collection_find(items, uid);
	if (item == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "lf.magic.use_item: the player carries no item %" G_GUINT64_FORMAT, uid);
		return FALSE;
	}
	/* drinking may remove the last bottle: keep it alive for the call */
	keep = (LfItem *)g_object_ref(item);
	/* a potion carries a recipe; a recipe sheet (misc items) is read, not drunk */
	if (lf_item_get_potion_recipe(keep) != 0 &&
	    lf_item_get_group(keep) != LF_ITEM_GROUP_MISC_ITEMS)
		used = lf_potion_drink(player_effects(player), keep, items, &refused);
	else
		used = lf_enchant_use_item(player_effects(player), keep, items, &refused);
	if (!used)
		g_message("lf.magic.use_item: %s", refused != NULL ? refused->message : "refused");
	lf_script_return_boolean(return_value, used);
	return TRUE;
}

const LfHostFunction lf_script_api_magic_functions[] = {
	{ "lf_magic_active_effects", host_magic_active_effects },
	{ "lf_magic_effect_count", host_magic_effect_count },
	{ "lf_magic_has_effect", host_magic_has_effect },
	{ "lf_magic_spell_count", host_magic_spell_count },
	{ "lf_magic_spell_name", host_magic_spell_name },
	{ "lf_magic_spell_effect", host_magic_spell_effect },
	{ "lf_magic_learn", host_magic_learn },
	{ "lf_magic_cast", host_magic_cast },
	{ "lf_magic_cast_standard", host_magic_cast_standard },
	{ "lf_magic_ready_spell", host_magic_ready_spell },
	{ "lf_magic_abort", host_magic_abort },
	{ "lf_magic_magicka", host_magic_magicka },
	{ "lf_magic_max_magicka", host_magic_max_magicka },
	{ "lf_magic_run_rounds", host_magic_run_rounds },
	{ "lf_magic_register_effect", host_magic_register_effect },
	{ "lf_magic_casting", host_magic_casting },
	{ "lf_magic_missiles", host_magic_missiles },
	{ "lf_magic_missile_position", host_magic_missile_position },
	{ "lf_magic_missile_impacted", host_magic_missile_impacted },
	{ "lf_magic_choice_key", host_magic_choice_key },
	{ "lf_magic_choice_count", host_magic_choice_count },
	{ "lf_magic_choice_label", host_magic_choice_label },
	{ "lf_magic_choose", host_magic_choose },
	{ "lf_magic_recipes", host_magic_recipes },
	{ "lf_magic_give_potion", host_magic_give_potion },
	{ "lf_magic_give_magic_item", host_magic_give_magic_item },
	{ "lf_magic_give_artifact", host_magic_give_artifact },
	{ "lf_magic_use_item", host_magic_use_item },
	{ NULL, NULL }
};
