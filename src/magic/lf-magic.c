/*
 * lf-magic.c - the session's magic system
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity's EntityEffectBroker.cs (the magic round
 * clock: one round per game minute, at most two days of catch-up rounds,
 * the timer reset on new games and loads; the standard spells) and
 * StartGameBehaviour.SetStartingSpells / EntityEffectManager.CreateSpellBundle
 * (MIT License, Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity).
 *
 * Data degrades: SPELLS.STD and MAGIC.DEF are optional; a missing file
 * is reported once with g_message(), a broken one (or a broken
 * configured path) with g_warning(), and its data stays empty.
 */

#include "librefall.h"
#include "magic/lf-magic-private.h"

struct _LfMagic {
	GObject           parent_instance;

	LfConfig         *config;      /* owned */
	LfHookBus        *hooks;       /* owned, nullable */
	LfEffectRegistry *registry;    /* owned */
	LfSpellsStd      *spells;      /* owned, nullable */
	LfMagicDef       *magic_def;   /* owned, nullable */
	guint32           last_minute; /* classic minute of the last round */
	gboolean          clock_set;
	guint             rounds;
};

G_DEFINE_FINAL_TYPE(LfMagic, lf_magic, G_TYPE_OBJECT)

static void
lf_magic_dispose(GObject *object)
{
	LfMagic *self;

	self = LF_MAGIC(object);
	g_clear_object(&self->config);
	g_clear_object(&self->hooks);
	g_clear_object(&self->registry);
	g_clear_object(&self->spells);
	g_clear_object(&self->magic_def);
	G_OBJECT_CLASS(lf_magic_parent_class)->dispose(object);
}

static void
lf_magic_class_init(LfMagicClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_magic_dispose;
}

static void
lf_magic_init(LfMagic *self)
{
	self->registry = lf_effect_registry_new_builtin();
}

/*
 * load_spells:
 * `magic.spells-path` when set (it must load: a broken explicit path is
 * reported, never replaced by a search), else SPELLS.STD in ARENA2 or
 * the DAGGER directory above it.
 */
static void
load_spells(
	LfMagic *self,
	LfVfs   *vfs
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *configured = NULL;
	g_autofree gchar *path = NULL;

	g_object_get(self->config, "magic-spells-path", &configured, NULL);
	if (configured != NULL && configured[0] != '\0') {
		/* a leading ~/ is the home directory; the stored option stays as written */
		path = lf_fs_expand_user_path(configured);
	} else if (vfs != NULL && lf_vfs_get_arena2_path(vfs) != NULL) {
		path = lf_spells_std_find(lf_vfs_get_arena2_path(vfs));
	}
	if (path == NULL) {
		/* a release without SPELLS.STD is not an error: say it once */
		if (vfs != NULL)
			g_message("magic: SPELLS.STD not found (set magic.spells-path): no standard spells");
		return;
	}
	self->spells = lf_spells_std_new_from_file(path, &error);
	if (self->spells == NULL) {
		g_warning("magic: %s: %s: no standard spells", path, error->message);
		return;
	}
	lf_effect_registry_set_standard_spells(self->registry, self->spells);
}

/*
 * load_mod_spells:
 * Every mod's SpellRecords.json on the VFS, bottom first (Daggerfall
 * Unity's TextAssetReader.Merge at RebuildClassicSpellsDict): an enemy
 * pack's custom spells (ids 500 ..) and changes to standard ones.  A
 * malformed file is logged and skipped.
 */
static void
load_mod_spells(
	LfMagic *self,
	LfVfs   *vfs
){
	g_autoptr(GPtrArray) paths = NULL;
	guint loaded;
	guint skipped;
	guint i;

	if (vfs == NULL)
		return;
	paths = lf_vfs_find_override_all(vfs, LF_MAGIC_MOD_SPELLS_FILE, NULL);
	loaded = 0;
	skipped = 0;
	for (i = 0; paths != NULL && i < paths->len; i++) {
		g_autoptr(GError) error = NULL;
		g_autofree gchar *text = NULL;
		const gchar *path;
		gsize length;
		guint file_loaded;
		guint file_skipped;

		path = (const gchar *)g_ptr_array_index(paths, i);
		if (!g_file_get_contents(path, &text, &length, &error) ||
		    !lf_effect_registry_merge_spell_records(self->registry, text, (gssize)length, path,
		                                            &file_loaded, &file_skipped, &error)) {
			g_warning("magic: %s: %s; its spells are skipped", path, error->message);
			continue;
		}
		loaded += file_loaded;
		skipped += file_skipped;
	}
	if (loaded + skipped > 0)
		g_message("magic: %u spell records from mods (%s), %u skipped", loaded,
		          LF_MAGIC_MOD_SPELLS_FILE, skipped);
}

static void
load_magic_def(
	LfMagic *self,
	LfVfs   *vfs
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;

	if (vfs == NULL)
		return;
	path = lf_vfs_find_arena2(vfs, "MAGIC.DEF");
	if (path == NULL) {
		g_message("magic: MAGIC.DEF not found: no magic items or artifacts");
		return;
	}
	self->magic_def = lf_magic_def_new_from_file(path, &error);
	if (self->magic_def == NULL)
		g_warning("magic: %s: %s: no magic items or artifacts", path, error->message);
}

LfMagic *
lf_magic_new(
	LfConfig  *config,
	LfHookBus *hooks,
	LfVfs     *vfs
){
	LfMagic *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(hooks == NULL || LF_IS_HOOK_BUS(hooks), NULL);
	g_return_val_if_fail(vfs == NULL || LF_IS_VFS(vfs), NULL);

	self = (LfMagic *)g_object_new(LF_TYPE_MAGIC, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	if (hooks != NULL)
		self->hooks = (LfHookBus *)g_object_ref(hooks);
	load_spells(self, vfs);
	load_mod_spells(self, vfs);
	load_magic_def(self, vfs);
	lf_potion_register_recipes(self->registry, lf_tables_get_default());
	return self;
}

LfEffectRegistry *
lf_magic_get_registry(LfMagic *self)
{
	g_return_val_if_fail(LF_IS_MAGIC(self), NULL);

	return self->registry;
}

LfSpellsStd *
lf_magic_get_spells(LfMagic *self)
{
	g_return_val_if_fail(LF_IS_MAGIC(self), NULL);

	return self->spells;
}

LfMagicDef *
lf_magic_get_magic_def(LfMagic *self)
{
	g_return_val_if_fail(LF_IS_MAGIC(self), NULL);

	return self->magic_def;
}

void
lf_magic_set_spells(
	LfMagic     *self,
	LfSpellsStd *spells
){
	g_return_if_fail(LF_IS_MAGIC(self));
	g_return_if_fail(spells == NULL || LF_IS_SPELLS_STD(spells));

	g_set_object(&self->spells, spells);
	lf_effect_registry_set_standard_spells(self->registry, spells);
}

void
lf_magic_set_magic_def(
	LfMagic    *self,
	LfMagicDef *magic_def
){
	g_return_if_fail(LF_IS_MAGIC(self));
	g_return_if_fail(magic_def == NULL || LF_IS_MAGIC_DEF(magic_def));

	g_set_object(&self->magic_def, magic_def);
}

/* --- the round clock --- */

void
lf_magic_reset_round_clock(
	LfMagic     *self,
	LfWorldTime *clock
){
	g_return_if_fail(LF_IS_MAGIC(self));
	g_return_if_fail(LF_IS_WORLD_TIME(clock));

	self->last_minute = lf_world_time_to_classic(clock);
	self->clock_set = TRUE;
	self->rounds = 0;
}

guint
lf_magic_get_rounds(LfMagic *self)
{
	g_return_val_if_fail(LF_IS_MAGIC(self), 0);

	return self->rounds;
}

/* one magic round for the player and every entity, then the hook */
static void
run_round(
	LfMagic   *self,
	LfSession *session
){
	LfEntityManager *entities;
	LfPlayer *player;
	guint i;

	player = lf_session_get_player(session);
	if (player != NULL)
		lf_effect_manager_magic_round(lf_entity_get_effects(LF_ENTITY(player)));
	entities = lf_session_get_entities(session);
	if (entities != NULL) {
		for (i = 0; i < lf_entity_manager_get_count(entities); i++)
			lf_effect_manager_magic_round(
				lf_entity_get_effects(lf_entity_manager_get_entity(entities, i)));
	}
	self->rounds++;
	if (self->hooks != NULL) {
		g_autoptr(LfHookEvent) event = NULL;

		event = lf_hook_event_new(LF_HOOK_MAGIC_ROUND);
		lf_hook_event_set_int(event, "round", self->rounds);
		lf_hook_event_set_int(event, "minute", self->last_minute);
		lf_hook_bus_emit(self->hooks, event);
	}
}

void
lf_magic_run_rounds(
	LfMagic   *self,
	LfSession *session,
	guint      rounds
){
	guint i;

	g_return_if_fail(LF_IS_MAGIC(self));
	g_return_if_fail(LF_IS_SESSION(session));

	for (i = 0; i < rounds; i++)
		run_round(self, session);
}

void
lf_magic_update(
	LfMagic   *self,
	LfSession *session,
	gdouble    delta
){
	LfWorldTime *clock;
	LfEntityManager *entities;
	LfPlayer *player;
	guint32 now;
	guint i;

	g_return_if_fail(LF_IS_MAGIC(self));
	g_return_if_fail(LF_IS_SESSION(session));

	/* --- magic rounds: one per game minute passed, capped --- */
	clock = lf_session_get_world_time(session);
	if (clock != NULL) {
		now = lf_world_time_to_classic(clock);
		if (!self->clock_set || now < self->last_minute) {
			lf_magic_reset_round_clock(self, clock);
		} else if (now > self->last_minute) {
			guint32 passed;
			guint catchup;

			passed = now - self->last_minute;
			catchup = MIN(passed, (guint32)LF_MAGIC_MAX_CATCHUP_ROUNDS);
			for (i = 0; i < catchup; i++) {
				self->last_minute = now - (passed - i - 1);
				run_round(self, session);
			}
			self->last_minute = now;
		}
	}

	/* --- per tick: constant effects, modifiers, automatic casts --- */
	player = lf_session_get_player(session);
	if (player != NULL)
		lf_effect_manager_update(lf_entity_get_effects(LF_ENTITY(player)), delta);
	entities = lf_session_get_entities(session);
	if (entities != NULL) {
		for (i = 0; i < lf_entity_manager_get_count(entities); i++)
			lf_effect_manager_update(
				lf_entity_get_effects(lf_entity_manager_get_entity(entities, i)), delta);
	}
}

/* --- starting spells --- */

/* a magic school among a custom class's primary or major skills */
static gboolean
has_magic_skill(const LfCareer *career)
{
	guint i;

	for (i = 0; i < 3; i++) {
		if ((career->primary_skills[i] >= LF_SKILL_DESTRUCTION &&
		     career->primary_skills[i] <= LF_SKILL_MYSTICISM) ||
		    (career->major_skills[i] >= LF_SKILL_DESTRUCTION &&
		     career->major_skills[i] <= LF_SKILL_MYSTICISM))
			return TRUE;
	}
	return FALSE;
}

GArray *
lf_magic_get_starting_spell_ids(
	LfMagic        *self,
	gint            class_index,
	const LfCareer *career
){
	g_autofree gchar *path = NULL;
	g_autoptr(GVariant) set = NULL;
	GArray *ids;
	gint64 custom_set;
	gint index;
	gsize i;

	g_return_val_if_fail(LF_IS_MAGIC(self), NULL);

	ids = g_array_new(FALSE, FALSE, sizeof(gint));
	if (class_index < 0) {
		if (career == NULL || !has_magic_skill(career))
			return ids;
		if (!lf_tables_lookup_int(lf_tables_get_default(), "starting-spells",
		                          "custom-class-set", &custom_set))
			return ids;
		index = (gint)custom_set;
	} else {
		index = class_index;
	}

	path = g_strdup_printf("classes/%d", index);
	set = lf_tables_lookup(lf_tables_get_default(), "starting-spells", path);
	if (set == NULL || !g_variant_is_of_type(set, G_VARIANT_TYPE("av")))
		return ids;
	for (i = 0; i < g_variant_n_children(set); i++) {
		g_autoptr(GVariant) boxed = NULL;
		g_autoptr(GVariant) value = NULL;
		gint id;

		boxed = g_variant_get_child_value(set, i);
		value = g_variant_get_variant(boxed);
		if (!g_variant_is_of_type(value, G_VARIANT_TYPE_INT64))
			continue;
		id = (gint)g_variant_get_int64(value);
		g_array_append_val(ids, id);
	}
	return ids;
}

guint
lf_magic_assign_starting_spells(
	LfMagic  *self,
	LfEntity *entity,
	gint      class_index
){
	g_autoptr(GArray) ids = NULL;
	LfSpellbook *book;
	guint added;
	guint i;

	g_return_val_if_fail(LF_IS_MAGIC(self), 0);
	g_return_val_if_fail(LF_IS_ENTITY(entity), 0);

	ids = lf_magic_get_starting_spell_ids(self, class_index, lf_entity_get_career(entity));
	book = lf_entity_get_spellbook(entity);
	added = 0;
	for (i = 0; i < ids->len; i++) {
		g_autoptr(LfEffectBundleSettings) spell = NULL;
		g_autoptr(GError) error = NULL;
		gint id;

		id = g_array_index(ids, gint, i);
		spell = lf_effect_registry_classic_spell_settings(self->registry, id, &error);
		if (spell == NULL) {
			g_debug("magic: starting spell %d skipped: %s", id, error->message);
			continue;
		}
		lf_spellbook_add_spell(book, spell);
		added++;
	}
	return added;
}

/* DFU CreateSpellBundle */
LfEffectBundleSettings *
lf_magic_create_spell_bundle(
	LfMagic                *self,
	const gchar            *key,
	LfEffectElement         element,
	const LfEffectSettings *settings
){
	LfEffectBundleSettings *bundle;
	LfEffect *template;

	g_return_val_if_fail(LF_IS_MAGIC(self), NULL);
	g_return_val_if_fail(key != NULL, NULL);

	bundle = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_CASTER, element);
	template = lf_effect_registry_get_template(self->registry, key);
	if (template != NULL) {
		g_autofree gchar *name = NULL;

		name = lf_effect_get_display_name(template);
		lf_effect_bundle_settings_set_name(bundle, name);
	}
	lf_effect_bundle_settings_add_effect(bundle, key, settings);
	return bundle;
}
