/*
 * lf-script-api-l10n.c - lf.l10n.*: the language and translation pack
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M9, U9.6), bound as the
 * nested table lf.l10n and as the flat names lf_l10n_*.  Everything
 * reads the default LfL10n, so scripts see what the UI draws:
 *
 *   language()                 the resolved language code ("en", "fr")
 *   pack()                     the loaded pack's directory, nil without one
 *   tr(text)                   an engine string translated (English when
 *                              the pack lacks it); mods translate their
 *                              own strings through the same table
 *   tr_plural(one, other, n)   a counted string by the language's rule
 *   lookup(collection, key)    any of the pack's tables
 *                              ("Internal_Strings", ...), nil when absent
 *
 * The language itself is the configuration's (lf.config_set("ui.language",
 * "de")), which switches it at once.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

static gboolean
host_l10n_language(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	(void)user_data;
	if (!lf_script_check_arity("lf.l10n.language", n_args, 0, 0, error))
		return FALSE;
	lf_script_return_string(return_value, lf_l10n_get_language(lf_l10n_get_default()));
	return TRUE;
}

static gboolean
host_l10n_pack(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	(void)user_data;
	if (!lf_script_check_arity("lf.l10n.pack", n_args, 0, 0, error))
		return FALSE;
	lf_script_return_string(return_value, lf_l10n_get_pack_path(lf_l10n_get_default()));
	return TRUE;
}

static gboolean
host_l10n_tr(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	const gchar *text;

	(void)scripting;
	(void)user_data;
	if (!lf_script_check_arity("lf.l10n.tr", n_args, 1, 1, error))
		return FALSE;
	text = lf_script_require_string("lf.l10n.tr", args, 0, error);
	if (text == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_l10n_translate(lf_l10n_get_default(), text));
	return TRUE;
}

static gboolean
host_l10n_tr_plural(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	const gchar *one;
	const gchar *other;
	gdouble n;

	(void)scripting;
	(void)user_data;
	if (!lf_script_check_arity("lf.l10n.tr_plural", n_args, 3, 3, error))
		return FALSE;
	one = lf_script_require_string("lf.l10n.tr_plural", args, 0, error);
	if (one == NULL)
		return FALSE;
	other = lf_script_require_string("lf.l10n.tr_plural", args, 1, error);
	if (other == NULL)
		return FALSE;
	if (!lf_script_require_number("lf.l10n.tr_plural", args, 2, &n, error))
		return FALSE;
	if (n < 0.0)
		n = -n;
	lf_script_return_string(return_value,
		lf_l10n_translate_plural(lf_l10n_get_default(), one, other,
		                         (gulong)MIN(n, (gdouble)G_MAXINT)));
	return TRUE;
}

static gboolean
host_l10n_lookup(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	const gchar *collection;
	const gchar *key;

	(void)scripting;
	(void)user_data;
	if (!lf_script_check_arity("lf.l10n.lookup", n_args, 2, 2, error))
		return FALSE;
	collection = lf_script_require_string("lf.l10n.lookup", args, 0, error);
	if (collection == NULL)
		return FALSE;
	key = lf_script_require_string("lf.l10n.lookup", args, 1, error);
	if (key == NULL)
		return FALSE;
	lf_script_return_string(return_value,
		lf_l10n_lookup(lf_l10n_get_default(), collection, key));
	return TRUE;
}

const LfHostFunction lf_script_api_l10n_functions[] = {
	{ "lf_l10n_language", host_l10n_language },
	{ "lf_l10n_pack", host_l10n_pack },
	{ "lf_l10n_tr", host_l10n_tr },
	{ "lf_l10n_tr_plural", host_l10n_tr_plural },
	{ "lf_l10n_lookup", host_l10n_lookup },
	{ NULL, NULL }
};
