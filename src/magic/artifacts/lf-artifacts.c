/*
 * lf-artifacts.c - the classic artifacts: catalogue, creation, rewards
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M9 lane special (U9.3).  Ported from Daggerfall Unity (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop): ItemEnums.ArtifactsSubTypes
 * (the catalogue), ItemHelper.GetArtifactTemplate (the n-th artifact
 * template of MAGIC.DEF is subtype n), ItemHelper.LegacyGetArtifactSubType
 * (names to subtypes), DaggerfallCharacterSheetWindow.UpdatePlayerValues
 * (the Oghma Infinium's 30 bonus points without a new level).  Item
 * creation itself is lf_magic_items_create() (DFU SetArtifact).  See
 * docs/magic/artifacts.org.
 */

#include "librefall.h"
#include "magic/artifacts/lf-artifacts.h"
#include "items/lf-magic-items-private.h"

#include <string.h>

/* the mark the Oghma Infinium's effect leaves on the player */
#define OGHMA_MARK "lf-oghma-level-up"

G_DEFINE_ENUM_TYPE(LfArtifact, lf_artifact,
	G_DEFINE_ENUM_VALUE(LF_ARTIFACT_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_ARTIFACT_MASQUE_OF_CLAVICUS, "masque-of-clavicus"),
	G_DEFINE_ENUM_VALUE(LF_ARTIFACT_MEHRUNES_RAZOR, "mehrunes-razor"),
	G_DEFINE_ENUM_VALUE(LF_ARTIFACT_MACE_OF_MOLAG_BAL, "mace-of-molag-bal"),
	G_DEFINE_ENUM_VALUE(LF_ARTIFACT_HIRCINE_RING, "hircine-ring"),
	G_DEFINE_ENUM_VALUE(LF_ARTIFACT_SANGUINE_ROSE, "sanguine-rose"),
	G_DEFINE_ENUM_VALUE(LF_ARTIFACT_OGHMA_INFINIUM, "oghma-infinium"),
	G_DEFINE_ENUM_VALUE(LF_ARTIFACT_WABBAJACK, "wabbajack"),
	G_DEFINE_ENUM_VALUE(LF_ARTIFACT_RING_OF_NAMIRA, "ring-of-namira"),
	G_DEFINE_ENUM_VALUE(LF_ARTIFACT_SKULL_OF_CORRUPTION, "skull-of-corruption"),
	G_DEFINE_ENUM_VALUE(LF_ARTIFACT_AZURAS_STAR, "azuras-star"),
	G_DEFINE_ENUM_VALUE(LF_ARTIFACT_VOLENDRUNG, "volendrung"),
	G_DEFINE_ENUM_VALUE(LF_ARTIFACT_WARLOCKS_RING, "warlocks-ring"),
	G_DEFINE_ENUM_VALUE(LF_ARTIFACT_AURIELS_BOW, "auriels-bow"),
	G_DEFINE_ENUM_VALUE(LF_ARTIFACT_NECROMANCERS_AMULET, "necromancers-amulet"),
	G_DEFINE_ENUM_VALUE(LF_ARTIFACT_CHRYSAMERE, "chrysamere"),
	G_DEFINE_ENUM_VALUE(LF_ARTIFACT_LORDS_MAIL, "lords-mail"),
	G_DEFINE_ENUM_VALUE(LF_ARTIFACT_STAFF_OF_MAGNUS, "staff-of-magnus"),
	G_DEFINE_ENUM_VALUE(LF_ARTIFACT_RING_OF_KHAJIIT, "ring-of-khajiit"),
	G_DEFINE_ENUM_VALUE(LF_ARTIFACT_EBONY_MAIL, "ebony-mail"),
	G_DEFINE_ENUM_VALUE(LF_ARTIFACT_AURIELS_SHIELD, "auriels-shield"),
	G_DEFINE_ENUM_VALUE(LF_ARTIFACT_SPELL_BREAKER, "spell-breaker"),
	G_DEFINE_ENUM_VALUE(LF_ARTIFACT_SKELETONS_KEY, "skeletons-key"),
	G_DEFINE_ENUM_VALUE(LF_ARTIFACT_EBONY_BLADE, "ebony-blade"))

/*
 * DFU ArtifactsSubTypes names (the special effects' keys and the quest
 * reward names) and the key of each artifact's own Special effect.
 */
static const struct {
	const gchar *name;
	const gchar *effect_key;
} catalogue[LF_ARTIFACT_COUNT] = {
	{ "Masque_of_Clavicus", "Masque_of_Clavicus" },
	{ "Mehrunes_Razor", "Mehrunes_Razor" },
	{ "Mace_of_Molag_Bal", "Mace_of_Molag_Bal" },
	{ "Hircine_Ring", NULL },
	{ "Sanguine_Rose", "Sanguine_Rose" },
	{ "Oghma_Infinium", "Oghma_Infinium" },
	{ "Wabbajack", "Wabbajack" },
	{ "Ring_of_Namira", "Ring_of_Namira" },
	{ "Skull_of_Corruption", "Skull_of_Corruption" },
	{ "Azuras_Star", "Azuras_Star" },
	{ "Volendrung", NULL },
	{ "Warlocks_Ring", NULL },
	{ "Auriels_Bow", NULL },
	{ "Necromancers_Amulet", NULL },
	{ "Chrysamere", NULL },
	{ "Lords_Mail", NULL },
	{ "Staff_of_Magnus", NULL },
	{ "Ring_of_Khajiit", NULL },
	{ "Ebony_Mail", NULL },
	{ "Auriels_Shield", NULL },
	{ "Spell_Breaker", NULL },
	{ "Skeletons_Key", NULL },
	{ "Ebony_Blade", NULL }
};

/* TRUE for a value of the catalogue */
static gboolean
valid_artifact(LfArtifact artifact)
{
	return (gint)artifact >= 0 && (gint)artifact < LF_ARTIFACT_COUNT;
}

const gchar *
lf_artifact_get_key(LfArtifact artifact)
{
	return valid_artifact(artifact) ? catalogue[artifact].name : NULL;
}

const gchar *
lf_artifact_get_effect_key(LfArtifact artifact)
{
	return valid_artifact(artifact) ? catalogue[artifact].effect_key : NULL;
}

/*
 * squash:
 * A name reduced to lower-case letters and digits: "Hircine's Ring",
 * "hircine-ring" and "Hircine_Ring" all become "hircinering" (DFU drops
 * apostrophes and turns spaces into underscores before comparing).
 */
static gchar *
squash(const gchar *name)
{
	GString *out;
	const gchar *p;

	out = g_string_new(NULL);
	for (p = name; *p != '\0'; p++) {
		if (g_ascii_isalnum(*p))
			g_string_append_c(out, g_ascii_tolower(*p));
	}
	return g_string_free(out, FALSE);
}

/*
 * lf_artifact_from_name:
 * DFU LegacyGetArtifactSubType: a name that contains an artifact's name
 * names it ("Mace of Molag Bal" and "the Mace of Molag Bal" both work).
 * No catalogue name contains another one, so the first match in
 * catalogue order is the only one.
 */
LfArtifact
lf_artifact_from_name(const gchar *name)
{
	g_autofree gchar *wanted = NULL;
	gint i;

	if (name == NULL)
		return LF_ARTIFACT_NONE;
	wanted = squash(name);
	if (wanted[0] == '\0')
		return LF_ARTIFACT_NONE;

	/* exact names first, then names contained in @name */
	for (i = 0; i < LF_ARTIFACT_COUNT; i++) {
		g_autofree gchar *have = NULL;

		have = squash(catalogue[i].name);
		if (strcmp(have, wanted) == 0)
			return (LfArtifact)i;
	}
	for (i = 0; i < LF_ARTIFACT_COUNT; i++) {
		g_autofree gchar *have = NULL;

		have = squash(catalogue[i].name);
		if (strstr(wanted, have) != NULL)
			return (LfArtifact)i;
	}

	/* the classic names that differ from DFU's identifiers */
	if (strstr(wanted, "hircine") != NULL)
		return LF_ARTIFACT_HIRCINE_RING;
	if (strstr(wanted, "clavicus") != NULL)
		return LF_ARTIFACT_MASQUE_OF_CLAVICUS;
	if (strstr(wanted, "khajiit") != NULL)
		return LF_ARTIFACT_RING_OF_KHAJIIT;
	if (strstr(wanted, "sanguine") != NULL)
		return LF_ARTIFACT_SANGUINE_ROSE;
	if (strstr(wanted, "mehrunes") != NULL)
		return LF_ARTIFACT_MEHRUNES_RAZOR;
	return LF_ARTIFACT_NONE;
}

gint
lf_artifacts_get_template_index(
	LfMagicDef *magic_def,
	LfArtifact  artifact
){
	guint i;

	g_return_val_if_fail(LF_IS_MAGIC_DEF(magic_def), -1);

	if (!valid_artifact(artifact))
		return -1;
	/* the n-th artifact template is subtype n */
	for (i = 0; i < lf_magic_def_get_count(magic_def); i++) {
		if (lf_magic_items_artifact_index(magic_def, i) == (gint)artifact)
			return (gint)i;
	}
	return -1;
}

LfArtifact
lf_artifacts_get_item_artifact(
	LfMagicDef *magic_def,
	LfItem     *item
){
	gint index;
	gint artifact;

	g_return_val_if_fail(LF_IS_MAGIC_DEF(magic_def), LF_ARTIFACT_NONE);
	g_return_val_if_fail(LF_IS_ITEM(item), LF_ARTIFACT_NONE);

	index = lf_item_get_artifact(item);
	if (index < 0)
		return LF_ARTIFACT_NONE;
	artifact = lf_magic_items_artifact_index(magic_def, (guint)index);
	return artifact >= 0 && artifact < LF_ARTIFACT_COUNT ? (LfArtifact)artifact : LF_ARTIFACT_NONE;
}

/* the session's MAGIC.DEF, or NULL with LF_ERROR_NOT_FOUND */
static LfMagicDef *
require_magic_def(
	LfSession  *session,
	GError    **error
){
	LfMagic *magic;
	LfMagicDef *magic_def;

	magic = lf_session_get_magic(session);
	magic_def = magic != NULL ? lf_magic_get_magic_def(magic) : NULL;
	if (magic_def == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "artifacts: the session has no MAGIC.DEF");
	return magic_def;
}

LfItem *
lf_artifacts_create(
	LfSession   *session,
	LfArtifact   artifact,
	GError     **error
){
	LfMagicDef *magic_def;
	LfPlayer *player;
	gint index;
	gint level;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (!valid_artifact(artifact)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "artifacts: %d is no artifact",
		            (gint)artifact);
		return NULL;
	}
	magic_def = require_magic_def(session, error);
	if (magic_def == NULL)
		return NULL;
	index = lf_artifacts_get_template_index(magic_def, artifact);
	if (index < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "artifacts: MAGIC.DEF has no template for %s (%u artifact templates)",
		            catalogue[artifact].name, lf_magic_items_get_artifact_count(magic_def));
		return NULL;
	}
	/* artifacts ignore the level (their material is fixed); the session
	 * behind the templates supplies the player's gender for the image */
	player = lf_session_get_player(session);
	level = player != NULL ? lf_entity_get_level(LF_ENTITY(player)) : 1;
	return lf_magic_items_create(magic_def, (guint)index, lf_session_get_item_templates(session),
	                             level, lf_session_get_random(session), error);
}

LfItem *
lf_artifacts_create_reward(
	LfSession    *session,
	const gchar  *name,
	GError      **error
){
	LfMagicDef *magic_def;
	LfArtifact artifact;
	gint index;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(name != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	artifact = lf_artifact_from_name(name);
	if (artifact != LF_ARTIFACT_NONE)
		return lf_artifacts_create(session, artifact, error);

	/* a name as the user's MAGIC.DEF spells it */
	magic_def = require_magic_def(session, error);
	if (magic_def == NULL)
		return NULL;
	index = lf_magic_items_find_artifact(magic_def, name);
	if (index < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "artifacts: no artifact named \"%s\"",
		            name);
		return NULL;
	}
	artifact = (LfArtifact)lf_magic_items_artifact_index(magic_def, (guint)index);
	return lf_artifacts_create(session, artifact, error);
}

/* inventory-changed for the player (reason "reward") */
static void
emit_inventory_changed(
	LfSession *session,
	LfPlayer  *player,
	LfItem    *item
){
	g_autoptr(LfHookEvent) event = NULL;
	LfHookBus *hooks;

	hooks = lf_session_get_hooks(session);
	if (hooks == NULL)
		return;
	event = lf_hook_event_new(LF_HOOK_INVENTORY_CHANGED);
	lf_hook_event_set_subject(event, G_OBJECT(player));
	lf_hook_event_set_int(event, "load-id", (gint64)lf_entity_get_load_id(LF_ENTITY(player)));
	lf_hook_event_set_string(event, "reason", "reward");
	lf_hook_event_set_int(event, "uid", (gint64)lf_item_get_uid(item));
	lf_hook_bus_emit(hooks, event);
}

LfItem *
lf_artifacts_give(
	LfSession   *session,
	LfArtifact   artifact,
	GError     **error
){
	g_autoptr(LfItem) item = NULL;
	LfPlayer *player;
	LfItem *stored;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	player = lf_session_get_player(session);
	if (player == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "artifacts: the session has no player");
		return NULL;
	}
	item = lf_artifacts_create(session, artifact, error);
	if (item == NULL)
		return NULL;
	stored = lf_item_collection_add(lf_entity_get_items(LF_ENTITY(player)), item);
	emit_inventory_changed(session, player, stored);
	return stored;
}

gboolean
lf_artifacts_player_has(
	LfSession  *session,
	LfArtifact  artifact
){
	LfItemCollection *items;
	LfMagicDef *magic_def;
	LfPlayer *player;
	guint i;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);

	player = lf_session_get_player(session);
	magic_def = lf_session_get_magic(session) != NULL
	            ? lf_magic_get_magic_def(lf_session_get_magic(session)) : NULL;
	if (player == NULL || magic_def == NULL || !valid_artifact(artifact))
		return FALSE;
	items = lf_entity_get_items(LF_ENTITY(player));
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		if (lf_artifacts_get_item_artifact(magic_def, lf_item_collection_get_item(items, i)) ==
		    artifact)
			return TRUE;
	}
	return FALSE;
}

/*
 * lf_artifacts_take_oghma_level_up:
 * The progression has no "add points" call yet (see the lane request),
 * so the points go in through its own save state: the state is read,
 * "bonus-points" raised (capped by the progression's own validation) and
 * restored.  The mark goes either way so a full pool does not retry.
 */
gboolean
lf_artifacts_take_oghma_level_up(LfSession *session)
{
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) changed = NULL;
	g_autoptr(GError) error = NULL;
	GVariantBuilder builder;
	GVariantIter iter;
	LfProgression *progression;
	LfPlayer *player;
	const gchar *key;
	GVariant *value;
	gint points;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);

	player = lf_session_get_player(session);
	if (player == NULL || g_object_get_data(G_OBJECT(player), OGHMA_MARK) == NULL)
		return FALSE;
	g_object_set_data(G_OBJECT(player), OGHMA_MARK, NULL);
	progression = lf_session_get_progression(session);
	if (progression == NULL)
		return FALSE;

	points = lf_progression_get_bonus_points(progression) + LF_ARTIFACT_OGHMA_BONUS_POOL;
	state = lf_progression_save_state(progression);
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_iter_init(&iter, state);
	while (g_variant_iter_next(&iter, "{&sv}", &key, &value)) {
		if (strcmp(key, "bonus-points") != 0)
			g_variant_builder_add(&builder, "{sv}", key, value);
		g_variant_unref(value);
	}
	g_variant_builder_add(&builder, "{sv}", "bonus-points", g_variant_new_int32(points));
	changed = g_variant_ref_sink(g_variant_builder_end(&builder));
	if (!lf_progression_restore_state(progression, changed, &error)) {
		g_message("artifacts: the Oghma Infinium's points were refused: %s", error->message);
		return FALSE;
	}
	return TRUE;
}
