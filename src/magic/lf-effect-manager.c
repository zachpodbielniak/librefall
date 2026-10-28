/*
 * lf-effect-manager.c - the live magic effects of one entity
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity's EntityEffectManager.cs (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity): SetReadySpell,
 * CastReadySpell, AssignBundle with TryAbsorption / TryReflection /
 * TryResistance, DoConstantEffects, DoMagicRound, RemoveBundle,
 * UpdateEntityMods, the disease, poison and cure helpers and the save
 * data.  DFU's per-frame Update() is lf_effect_manager_update(); its
 * magic round event is lf_effect_manager_magic_round(), driven by
 * #LfMagic once per game minute.
 *
 * Ownership: the entity owns the manager; the manager knows its entity
 * and session through weak pointers.  The manager owns its live bundles,
 * which own their effects.  Bundles removed during a magic round are
 * queued and dropped when the round ends, so effects may remove bundles
 * (their own included) while the round iterates over a snapshot.
 */

#include "librefall.h"
#include "magic/lf-magic-private.h"
#include "entity/lf-entity-private.h"

#include <string.h>

/* DFU SpellAbsorptionFlags (DFCareer) */
#define ABSORB_IN_LIGHT    (1u)
#define ABSORB_IN_DARKNESS (2u)
#define ABSORB_ALWAYS      (4u)

struct _LfEffectManager {
	GObject          parent_instance;

	LfEntity        *entity;           /* weak */
	LfSession       *session;          /* weak */
	LfRandom        *random;           /* owned fallback, lazily */

	GPtrArray       *bundles;          /* LfLiveBundle, owned */
	GPtrArray       *pending;          /* LfLiveBundle refs to remove */
	gint             round_depth;      /* > 0 while a magic round runs */

	/* the ready spell (DFU readySpell, lastSpell, ...) */
	LfEffectBundle  *ready;            /* owned, nullable */
	LfEffectBundle  *last;             /* owned, nullable */
	gint             ready_cost;
	gint             last_cost;
	gboolean         ready_no_cost;
	gboolean         cast_in_progress;

	/* summed modifiers (DFU combined* arrays) and direct modifiers */
	gint             direct_stat[LF_ATTRIBUTE_COUNT];
	gint             direct_skill[LF_SKILL_COUNT];
	gint             direct_resist[LF_RESIST_ELEMENT_COUNT];
	gint             stat[LF_ATTRIBUTE_COUNT];
	gint             stat_max[LF_ATTRIBUTE_COUNT];
	gint             skill[LF_SKILL_COUNT];
	gint             resist[LF_RESIST_ELEMENT_COUNT];
	gint             vital_stat[LF_ATTRIBUTE_COUNT]; /* stat mods of the last
	                                                  * vital maxima refresh */

	/* constant state of this tick */
	guint            flags;
	guint            concealment;
	gint             modifiers[LF_EFFECT_MODIFIER_COUNT];
	gint             resist_chance[LF_RESIST_ELEMENT_COUNT];
	gboolean         resisting[LF_RESIST_ELEMENT_COUNT];
};

G_DEFINE_FINAL_TYPE(LfEffectManager, lf_effect_manager, G_TYPE_OBJECT)

enum {
	SIGNAL_BUNDLE_ASSIGNED,
	SIGNAL_BUNDLE_REMOVED,
	SIGNAL_READY_SPELL_CHANGED,
	SIGNAL_SPELL_RELEASED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_effect_manager_dispose(GObject *object)
{
	LfEffectManager *self;

	self = LF_EFFECT_MANAGER(object);
	g_ptr_array_set_size(self->pending, 0);
	g_ptr_array_set_size(self->bundles, 0);
	g_clear_object(&self->ready);
	g_clear_object(&self->last);
	g_clear_object(&self->random);
	g_clear_weak_pointer(&self->entity);
	g_clear_weak_pointer(&self->session);
	G_OBJECT_CLASS(lf_effect_manager_parent_class)->dispose(object);
}

static void
lf_effect_manager_finalize(GObject *object)
{
	LfEffectManager *self;

	self = LF_EFFECT_MANAGER(object);
	g_ptr_array_unref(self->pending);
	g_ptr_array_unref(self->bundles);
	G_OBJECT_CLASS(lf_effect_manager_parent_class)->finalize(object);
}

static void
lf_effect_manager_class_init(LfEffectManagerClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_effect_manager_dispose;
	object_class->finalize = lf_effect_manager_finalize;

	/* LfEffectManager::bundle-assigned (documented in the header) */
	signals[SIGNAL_BUNDLE_ASSIGNED] = g_signal_new("bundle-assigned",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 1, LF_TYPE_LIVE_BUNDLE);
	signals[SIGNAL_BUNDLE_REMOVED] = g_signal_new("bundle-removed",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 1, LF_TYPE_LIVE_BUNDLE);
	signals[SIGNAL_READY_SPELL_CHANGED] = g_signal_new("ready-spell-changed",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 0);
	signals[SIGNAL_SPELL_RELEASED] = g_signal_new("spell-released",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 1, LF_TYPE_EFFECT_BUNDLE);
}

static void
lf_effect_manager_init(LfEffectManager *self)
{
	self->bundles = g_ptr_array_new_with_free_func(g_object_unref);
	self->pending = g_ptr_array_new_with_free_func(g_object_unref);
}

LfEffectManager *
lf_effect_manager_new(LfEntity *entity)
{
	LfEffectManager *self;

	g_return_val_if_fail(LF_IS_ENTITY(entity), NULL);

	self = (LfEffectManager *)g_object_new(LF_TYPE_EFFECT_MANAGER, NULL);
	g_set_weak_pointer(&self->entity, entity);
	return self;
}

LfEntity *
lf_effect_manager_get_entity(LfEffectManager *self)
{
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), NULL);

	return self->entity;
}

gboolean
lf_effect_manager_is_player(LfEffectManager *self)
{
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), FALSE);

	return self->entity != NULL && LF_IS_PLAYER(self->entity);
}

void
lf_effect_manager_set_session(
	LfEffectManager *self,
	LfSession       *session
){
	g_return_if_fail(LF_IS_EFFECT_MANAGER(self));
	g_return_if_fail(session == NULL || LF_IS_SESSION(session));

	g_set_weak_pointer(&self->session, session);
}

LfSession *
lf_effect_manager_get_session(LfEffectManager *self)
{
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), NULL);

	return self->session;
}

LfEffectRegistry *
lf_effect_manager_get_registry(LfEffectManager *self)
{
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), NULL);

	if (self->session != NULL && lf_session_get_magic(self->session) != NULL)
		return lf_magic_get_registry(lf_session_get_magic(self->session));
	return lf_effect_registry_get_default();
}

LfRandom *
lf_effect_manager_get_random(LfEffectManager *self)
{
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), NULL);

	if (self->session != NULL && lf_session_get_random(self->session) != NULL)
		return lf_session_get_random(self->session);
	if (self->random == NULL)
		self->random = lf_random_new(0);
	return self->random;
}

LfHookBus *
lf_effect_manager_get_hooks(LfEffectManager *self)
{
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), NULL);

	if (self->session != NULL)
		return lf_session_get_hooks(self->session);
	if (self->entity != NULL)
		return lf_entity_get_hook_bus(self->entity);
	return NULL;
}

void
lf_effect_manager_post_message(
	LfEffectManager *self,
	const gchar     *text
){
	g_return_if_fail(LF_IS_EFFECT_MANAGER(self));
	g_return_if_fail(text != NULL);

	if (self->session != NULL && lf_effect_manager_is_player(self))
		lf_session_post_message(self->session, text);
	else
		g_debug("magic: %s: %s", self->entity != NULL ? lf_entity_get_name(self->entity) : "?",
		        text);
}

/* --- small helpers --- */

static LfConfig *
get_config(LfEffectManager *self)
{
	return self->session != NULL ? lf_session_get_config(self->session) : NULL;
}

/* debug.unlimited-magicka applies to the player only */
static gboolean
unlimited_magicka(LfEffectManager *self)
{
	LfConfig *config;
	gboolean unlimited;

	config = get_config(self);
	if (config == NULL || !lf_effect_manager_is_player(self))
		return FALSE;
	g_object_get(config, "debug-unlimited-magicka", &unlimited, NULL);
	return unlimited;
}

static gboolean
is_silenced(LfEffectManager *self)
{
	return (self->flags & LF_ENTITY_EFFECT_FLAGS_SILENCED) != 0;
}

/* the entity whose skills price spells: the player (DFU default) */
static LfEntity *
cost_entity(LfEffectManager *self)
{
	if (self->session != NULL && lf_session_get_player(self->session) != NULL)
		return LF_ENTITY(lf_session_get_player(self->session));
	return self->entity;
}

/* the live bundles' effects as one array of new references (iteration
 * stays safe while effects add or remove bundles) */
static GPtrArray *
snapshot_bundles(LfEffectManager *self)
{
	GPtrArray *copy;
	guint i;

	copy = g_ptr_array_new_full(self->bundles->len, g_object_unref);
	for (i = 0; i < self->bundles->len; i++)
		g_ptr_array_add(copy, g_object_ref(g_ptr_array_index(self->bundles, i)));
	return copy;
}

static GPtrArray *
snapshot_effects(LfLiveBundle *bundle)
{
	GPtrArray *effects;
	GPtrArray *copy;
	guint i;

	effects = lf_live_bundle_get_effects_private(bundle);
	copy = g_ptr_array_new_full(effects->len, g_object_unref);
	for (i = 0; i < effects->len; i++)
		g_ptr_array_add(copy, g_object_ref(g_ptr_array_index(effects, i)));
	return copy;
}

/* --- hooks --- */

void
lf_effect_emit_hook_private(
	LfEffect    *effect,
	LfHookPoint  point,
	gint         magnitude
){
	g_autoptr(LfHookEvent) event = NULL;
	LfEffectManager *manager;
	LfHookBus *hooks;
	LfEntity *host;
	LfEntity *caster;
	LfLiveBundle *bundle;

	manager = lf_effect_get_manager(effect);
	host = lf_effect_get_entity(effect);
	if (manager == NULL || host == NULL)
		return;
	hooks = lf_effect_manager_get_hooks(manager);
	if (hooks == NULL)
		return;

	event = lf_hook_event_new(point);
	lf_hook_event_set_string(event, "key", lf_effect_get_key(effect));
	lf_hook_event_set_int(event, "target-load-id", (gint64)lf_entity_get_load_id(host));
	lf_hook_event_set_string(event, "target-kind",
	                         lf_enum_to_nick(LF_TYPE_ENTITY_KIND, (gint)lf_entity_get_kind(host)));
	caster = lf_effect_get_caster(effect);
	if (caster != NULL)
		lf_hook_event_set_int(event, "caster-load-id", (gint64)lf_entity_get_load_id(caster));
	bundle = lf_effect_get_bundle(effect);
	if (bundle != NULL) {
		lf_hook_event_set_string(event, "bundle", lf_live_bundle_get_name(bundle));
		lf_hook_event_set_string(event, "bundle-type",
		                         lf_enum_to_nick(LF_TYPE_BUNDLE_TYPE,
		                                         (gint)lf_live_bundle_get_bundle_type(bundle)));
	}
	lf_hook_event_set_int(event, "rounds", lf_effect_get_rounds_remaining(effect));
	if (magnitude >= 0)
		lf_hook_event_set_int(event, "magnitude", magnitude);
	lf_hook_event_set_subject(event, G_OBJECT(host));
	lf_hook_bus_emit(hooks, event);
}

/* the fields spell-cast and spell-hit share */
static void
fill_spell_fields(
	LfHookEvent            *event,
	LfEffectBundleSettings *settings
){
	lf_hook_event_set_string(event, "spell", settings->name != NULL ? settings->name : "");
	lf_hook_event_set_string(event, "target",
	                         lf_enum_to_nick(LF_TYPE_EFFECT_TARGET, (gint)settings->target));
	lf_hook_event_set_string(event, "element",
	                         lf_enum_to_nick(LF_TYPE_EFFECT_ELEMENT, (gint)settings->element));
	lf_hook_event_set_int(event, "standard-spell", settings->standard_spell_index);
}

/* --- the ready spell --- */

gboolean
lf_effect_manager_set_ready_spell(
	LfEffectManager         *self,
	LfEffectBundleSettings  *settings,
	gboolean                 no_cost,
	GError                 **error
){
	gint cost;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), FALSE);
	g_return_val_if_fail(settings != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->entity == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the caster is gone");
		return FALSE;
	}
	if (!no_cost && is_silenced(self)) {
		lf_effect_manager_abort_ready_spell(self);
		lf_effect_manager_post_message(self, LF_MAGIC_MSG_SILENCED);
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the caster is silenced");
		return FALSE;
	}
	if (self->cast_in_progress) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "a cast is in progress");
		return FALSE;
	}
	if (settings->version < LF_EFFECT_BUNDLE_VERSION || settings->effects->len == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "spell '%s' has version %d and %u effects", settings->name != NULL
		            ? settings->name : "", settings->version, settings->effects->len);
		return FALSE;
	}

	lf_magic_total_costs(lf_effect_manager_get_registry(self), settings, cost_entity(self),
	                     NULL, &cost);

	/* the player needs the spell points now (classic enemies cast while
	 * they have any) */
	if (lf_effect_manager_is_player(self) && !no_cost &&
	    lf_entity_get_magicka(self->entity) < cost &&
	    !lf_player_get_god_mode(LF_PLAYER(self->entity)) && !unlimited_magicka(self)) {
		lf_effect_manager_post_message(self, LF_MAGIC_MSG_NO_SPELL_POINTS);
		g_clear_object(&self->ready);
		self->ready_cost = 0;
		g_signal_emit(self, signals[SIGNAL_READY_SPELL_CHANGED], 0);
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "the spell costs %d spell points, %d left", cost,
		            lf_entity_get_magicka(self->entity));
		return FALSE;
	}

	g_clear_object(&self->ready);
	/* M11 (U11.4): a grown signature spell carries its extra effect */
	if (lf_effect_manager_is_player(self) && self->session != NULL &&
	    lf_mastery_get_for_session(self->session) != NULL) {
		g_autoptr(LfEffectBundleSettings) decorated = NULL;

		decorated = lf_mastery_decorate_spell(lf_mastery_get_for_session(self->session), settings);
		self->ready = lf_effect_bundle_new(decorated, self->entity);
	} else {
		self->ready = lf_effect_bundle_new(settings, self->entity);
	}
	self->ready_cost = cost;
	self->ready_no_cost = no_cost;
	g_signal_emit(self, signals[SIGNAL_READY_SPELL_CHANGED], 0);
	return TRUE;
}

gboolean
lf_effect_manager_set_ready_spell_classic(
	LfEffectManager  *self,
	gint              spell_id,
	gboolean          no_cost,
	GError          **error
){
	g_autoptr(LfEffectBundleSettings) settings = NULL;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	settings = lf_effect_registry_classic_spell_settings(lf_effect_manager_get_registry(self),
	                                                     spell_id, error);
	if (settings == NULL)
		return FALSE;
	return lf_effect_manager_set_ready_spell(self, settings, no_cost, error);
}

LfEffectBundle *
lf_effect_manager_get_ready_spell(LfEffectManager *self)
{
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), NULL);

	return self->ready;
}

gint
lf_effect_manager_get_ready_spell_cost(LfEffectManager *self)
{
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), 0);

	return self->ready != NULL && !self->ready_no_cost ? self->ready_cost : 0;
}

LfEffectBundle *
lf_effect_manager_get_last_spell(LfEffectManager *self)
{
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), NULL);

	return self->last;
}

void
lf_effect_manager_abort_ready_spell(LfEffectManager *self)
{
	g_return_if_fail(LF_IS_EFFECT_MANAGER(self));

	if (self->ready == NULL || self->cast_in_progress)
		return;
	g_clear_object(&self->ready);
	self->ready_cost = 0;
	self->ready_no_cost = FALSE;
	g_signal_emit(self, signals[SIGNAL_READY_SPELL_CHANGED], 0);
}

gboolean
lf_effect_manager_is_cast_in_progress(LfEffectManager *self)
{
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), FALSE);

	return self->cast_in_progress;
}

/* DFU TallyPlayerReadySpellEffectSkills: one use of each effect's school */
static void
tally_spell_skills(
	LfEffectManager        *self,
	LfEffectBundleSettings *settings
){
	LfEffectRegistry *registry;
	guint i;

	if (!lf_effect_manager_is_player(self))
		return;
	registry = lf_effect_manager_get_registry(self);
	for (i = 0; i < settings->effects->len; i++) {
		const LfEffectEntry *entry;
		LfEffect *template;
		LfSkill skill;

		entry = (const LfEffectEntry *)g_ptr_array_index(settings->effects, i);
		template = lf_effect_registry_get_template(registry, entry->key);
		if (template == NULL)
			continue;
		skill = lf_effect_get_properties(template)->magic_skill;
		if (skill >= 0 && skill < LF_SKILL_COUNT)
			lf_player_tally_skill(LF_PLAYER(self->entity), skill, 1);
	}
}

gboolean
lf_effect_manager_cast_ready_spell(
	LfEffectManager  *self,
	GError          **error
){
	g_autoptr(LfHookEvent) event = NULL;
	LfEffectBundleSettings *settings;
	LfSpellCast *caster;
	LfHookBus *hooks;
	gboolean allowed;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* --- the checks of DFU CastReadySpell --- */
	if (self->ready == NULL || self->entity == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no spell is ready");
		return FALSE;
	}
	if (!self->ready_no_cost && is_silenced(self)) {
		g_clear_object(&self->ready);
		lf_effect_manager_post_message(self, LF_MAGIC_MSG_SILENCED);
		g_signal_emit(self, signals[SIGNAL_READY_SPELL_CHANGED], 0);
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the caster is silenced");
		return FALSE;
	}
	if (self->cast_in_progress) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "a cast is in progress");
		return FALSE;
	}
	settings = lf_effect_bundle_get_settings(self->ready);

	/* --- spell-cast (decision) --- */
	hooks = lf_effect_manager_get_hooks(self);
	if (hooks != NULL) {
		event = lf_hook_event_new(LF_HOOK_SPELL_CAST);
		lf_hook_event_set_int(event, "caster-load-id",
		                      (gint64)lf_entity_get_load_id(self->entity));
		lf_hook_event_set_string(event, "caster-kind",
		                         lf_enum_to_nick(LF_TYPE_ENTITY_KIND,
		                                         (gint)lf_entity_get_kind(self->entity)));
		fill_spell_fields(event, settings);
		lf_hook_event_set_int(event, "cost", lf_effect_manager_get_ready_spell_cost(self));
		lf_hook_event_set_boolean(event, "free", self->ready_no_cost);
		lf_hook_event_set_subject(event, G_OBJECT(self->entity));
		allowed = lf_hook_bus_emit(hooks, event);
		if (!allowed) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
			            "a spell-cast handler cancelled the cast");
			return FALSE;
		}
	}

	/* --- a player's touch spell needs someone in reach --- */
	caster = self->session != NULL ? lf_session_get_spell_cast(self->session) : NULL;
	if (lf_effect_manager_is_player(self) && settings->target == LF_EFFECT_TARGET_TOUCH &&
	    caster != NULL && lf_spell_cast_find_touch_target(caster, self->entity) == NULL &&
	    lf_spell_cast_find_touch_townsperson(caster, self->entity) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no target in reach");
		return FALSE;
	}

	/* --- pay, tally, begin --- */
	if (!self->ready_no_cost && !unlimited_magicka(self))
		lf_entity_set_magicka(self->entity,
		                      MAX(lf_entity_get_magicka(self->entity) - self->ready_cost, 0));
	tally_spell_skills(self, settings);
	/* M11 (U11.4): the signature spell grows with every paid cast */
	if (lf_effect_manager_is_player(self) && !self->ready_no_cost && self->session != NULL &&
	    lf_mastery_get_for_session(self->session) != NULL)
		lf_mastery_note_cast(lf_mastery_get_for_session(self->session), settings);
	self->last_cost = self->ready_no_cost ? 0 : self->ready_cost;
	self->cast_in_progress = TRUE;

	/* the session's caster plays the animation and releases the spell by
	 * its target type; a manager outside a session (tests, tools) has
	 * none and releases at once */
	if (caster != NULL) {
		if (lf_spell_cast_begin(caster, self->entity, self->ready, error))
			return TRUE;
		self->cast_in_progress = FALSE;
		return FALSE;
	}
	lf_effect_manager_release_spell(self, NULL);
	return TRUE;
}

gboolean
lf_effect_manager_recast_last_spell(
	LfEffectManager  *self,
	GError          **error
){
	LfEffectBundle *last;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->last == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no spell was cast yet");
		return FALSE;
	}
	last = self->last;
	return lf_effect_manager_set_ready_spell(self, lf_effect_bundle_get_settings(last), FALSE,
	                                         error);
}

LfLiveBundle *
lf_effect_manager_receive_spell(
	LfEffectManager *self,
	LfEffectBundle  *bundle
){
	LfHookBus *hooks;
	LfEntity *caster;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), NULL);
	g_return_val_if_fail(LF_IS_EFFECT_BUNDLE(bundle), NULL);

	hooks = lf_effect_manager_get_hooks(self);
	if (hooks != NULL && self->entity != NULL) {
		g_autoptr(LfHookEvent) event = NULL;

		event = lf_hook_event_new(LF_HOOK_SPELL_HIT);
		caster = lf_effect_bundle_get_caster(bundle);
		if (caster != NULL)
			lf_hook_event_set_int(event, "caster-load-id",
			                      (gint64)lf_entity_get_load_id(caster));
		lf_hook_event_set_int(event, "target-load-id",
		                      (gint64)lf_entity_get_load_id(self->entity));
		fill_spell_fields(event, lf_effect_bundle_get_settings(bundle));
		lf_hook_event_set_subject(event, G_OBJECT(self->entity));
		lf_hook_bus_emit(hooks, event);
	}
	return lf_effect_manager_assign_bundle(self, bundle, LF_ASSIGN_FLAGS_NONE);
}

void
lf_effect_manager_release_spell(
	LfEffectManager *self,
	LfEntity        *target
){
	g_autoptr(LfEffectBundle) bundle = NULL;
	LfEffectTarget target_type;

	g_return_if_fail(LF_IS_EFFECT_MANAGER(self));
	g_return_if_fail(target == NULL || LF_IS_ENTITY(target));

	if (self->ready == NULL)
		return;
	bundle = (LfEffectBundle *)g_object_ref(self->ready);
	target_type = lf_effect_bundle_get_settings(bundle)->target;
	if (target_type == LF_EFFECT_TARGET_CASTER)
		lf_effect_manager_assign_bundle(self, bundle, LF_ASSIGN_FLAGS_NONE);
	else if (target_type == LF_EFFECT_TARGET_TOUCH && target != NULL)
		lf_effect_manager_receive_spell(lf_entity_get_effects(target), bundle);
	else
		g_debug("magic: %s spell released without a caster object: dropped",
		        lf_enum_to_nick(LF_TYPE_EFFECT_TARGET, (gint)target_type));
	lf_effect_manager_spell_released(self);
}

void
lf_effect_manager_spell_released(LfEffectManager *self)
{
	g_autoptr(LfEffectBundle) released = NULL;

	g_return_if_fail(LF_IS_EFFECT_MANAGER(self));

	if (self->ready == NULL) {
		self->cast_in_progress = FALSE;
		return;
	}
	released = (LfEffectBundle *)g_object_ref(self->ready);
	g_set_object(&self->last, self->ready);
	g_clear_object(&self->ready);
	self->ready_cost = 0;
	self->ready_no_cost = FALSE;
	self->cast_in_progress = FALSE;
	g_signal_emit(self, signals[SIGNAL_SPELL_RELEASED], 0, released);
	g_signal_emit(self, signals[SIGNAL_READY_SPELL_CHANGED], 0);
}

/* --- absorption, reflection, resistance --- */

/* the player is inside (dungeon, building) for "in darkness" absorption */
static gboolean
player_inside(LfEffectManager *self)
{
	LfWorld *world;

	if (self->session == NULL)
		return FALSE;
	world = lf_session_get_world(self->session);
	return world != NULL && lf_world_get_space(world) != LF_SPACE_EXTERIOR &&
	       lf_world_get_space(world) != LF_SPACE_NONE;
}

static gboolean
is_night(LfEffectManager *self)
{
	LfWorldTime *clock;

	if (self->session == NULL)
		return FALSE;
	clock = lf_session_get_world_time(self->session);
	return clock != NULL && lf_world_time_is_night(clock);
}

/* DFU TryCareerBasedAbsorption */
static gboolean
career_absorbs(LfEffectManager *self)
{
	LfCareer *career;

	career = lf_entity_get_career(self->entity);
	if (career == NULL || career->spell_absorption == 0)
		return FALSE;
	if ((career->spell_absorption & ABSORB_ALWAYS) != 0)
		return TRUE;
	if ((career->spell_absorption & ABSORB_IN_DARKNESS) != 0 &&
	    (player_inside(self) || is_night(self)))
		return TRUE;
	if ((career->spell_absorption & ABSORB_IN_LIGHT) != 0 && self->session != NULL &&
	    !player_inside(self) && !is_night(self))
		return TRUE;
	return FALSE;
}

/*
 * try_absorption:
 * DFU TryAbsorption: destruction only; the cost as if the host cast it
 * must fit the free spell points; then the Spell Absorption effect's
 * chance, the career's absorption, or the constant absorbing flag.
 */
static gboolean
try_absorption(
	LfEffectManager *self,
	LfEffect        *effect,
	LfEffectTarget   target,
	gint            *out_points
){
	LfEffect *absorb;
	gint cost;
	gint available;

	*out_points = 0;
	if (lf_effect_get_properties(effect)->magic_skill != LF_SKILL_DESTRUCTION)
		return FALSE;
	cost = lf_magic_effect_casting_cost(effect, target, self->entity);
	available = lf_entity_get_max_magicka(self->entity) - lf_entity_get_magicka(self->entity);
	if (cost > available)
		return FALSE;
	*out_points = cost;

	absorb = lf_effect_manager_find_incumbent(self, LF_EFFECT_KEY_SPELL_ABSORPTION);
	if (absorb != NULL) {
		const LfEffectSettings *s;
		gint chance;

		s = lf_effect_get_settings(absorb);
		chance = s->chance_base + s->chance_plus *
		         (lf_entity_get_level(self->entity) / MAX(s->chance_per_level, 1));
		if (lf_random_success_roll(lf_effect_manager_get_random(self), chance))
			return TRUE;
	}
	if (career_absorbs(self))
		return TRUE;
	return (self->flags & LF_ENTITY_EFFECT_FLAGS_ABSORBING_SPELLS) != 0;
}

/* DFU TryReflection: once per bundle, back onto its caster */
static gboolean
try_reflection(
	LfEffectManager *self,
	LfEffectBundle  *bundle
){
	LfEffect *reflect;
	LfEntity *caster;

	if (lf_effect_bundle_get_reflected_count(bundle) > 0)
		return FALSE;
	reflect = lf_effect_manager_find_incumbent(self, LF_EFFECT_KEY_SPELL_REFLECTION);
	caster = lf_effect_bundle_get_caster(bundle);
	if (reflect == NULL || caster == NULL || caster == self->entity)
		return FALSE;
	if (!lf_effect_roll_chance(reflect))
		return FALSE;
	lf_effect_bundle_increment_reflected_count(bundle);
	lf_effect_manager_assign_bundle(lf_entity_get_effects(caster), bundle, LF_ASSIGN_FLAGS_NONE);
	if (lf_effect_manager_is_player(self))
		lf_effect_manager_post_message(self, LF_MAGIC_MSG_REFLECTED);
	return TRUE;
}

/* DFU TryResistance: never against caster-only spells */
static gboolean
try_resistance(
	LfEffectManager *self,
	LfEffectBundle  *bundle
){
	LfEffect *resist;

	resist = lf_effect_manager_find_incumbent(self, LF_EFFECT_KEY_SPELL_RESISTANCE);
	if (resist == NULL)
		return FALSE;
	if (lf_effect_bundle_get_settings(bundle)->target == LF_EFFECT_TARGET_CASTER)
		return FALSE;
	if (!lf_effect_roll_chance(resist))
		return FALSE;
	if (lf_effect_manager_is_player(self))
		lf_effect_manager_post_message(self, LF_MAGIC_MSG_RESISTED);
	return TRUE;
}

/* --- assigning --- */

LfLiveBundle *
lf_effect_manager_assign_bundle(
	LfEffectManager *self,
	LfEffectBundle  *bundle,
	guint            flags
){
	g_autoptr(LfLiveBundle) live = NULL;
	LfEffectBundleSettings *settings;
	LfEffectRegistry *registry;
	LfEntity *caster;
	gboolean show_failures;
	gboolean bypass_saving;
	gboolean special_infection;
	gboolean bypass_chance;
	gboolean is_spell;
	gint total_absorbed;
	guint i;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), NULL);
	g_return_val_if_fail(LF_IS_EFFECT_BUNDLE(bundle), NULL);

	if (self->entity == NULL)
		return NULL;
	settings = lf_effect_bundle_get_settings(bundle);
	if (settings->effects->len == 0) {
		g_warning("magic: bundle '%s' has no effects", settings->name != NULL ? settings->name : "");
		return NULL;
	}

	show_failures = (flags & LF_ASSIGN_FLAGS_SHOW_NON_PLAYER_FAILURES) != 0;
	bypass_saving = (flags & LF_ASSIGN_FLAGS_BYPASS_SAVING_THROWS) != 0;
	special_infection = (flags & LF_ASSIGN_FLAGS_SPECIAL_INFECTION) != 0;
	bypass_chance = (flags & LF_ASSIGN_FLAGS_BYPASS_CHANCE) != 0;
	is_spell = settings->bundle_type == LF_BUNDLE_TYPE_SPELL;

	/* --- the instanced bundle --- */
	caster = lf_effect_bundle_get_caster(bundle);
	live = lf_live_bundle_new(settings, caster);
	lf_live_bundle_set_from_equipped_item(live, lf_effect_bundle_get_from_equipped_item(bundle));
	lf_live_bundle_set_cast_by_item(live, lf_effect_bundle_get_cast_by_item(bundle));
	registry = lf_effect_manager_get_registry(self);

	total_absorbed = 0;
	for (i = 0; i < settings->effects->len; i++) {
		g_autoptr(LfEffect) effect = NULL;
		const LfEffectEntry *entry;
		const LfEffectProperties *props;

		entry = (const LfEffectEntry *)g_ptr_array_index(settings->effects, i);
		effect = lf_effect_registry_instantiate(registry, entry->key, &entry->settings);
		if (effect == NULL) {
			g_warning("magic: unknown effect '%s' in bundle '%s'", entry->key,
			          settings->name != NULL ? settings->name : "");
			continue;
		}
		lf_effect_set_enchantment_param(effect, entry->enchantment_param);
		props = lf_effect_get_properties(effect);

		/* hard immunities (vampires and lycanthropes, careers) */
		if (settings->bundle_type == LF_BUNDLE_TYPE_DISEASE && !special_infection &&
		    lf_effect_manager_is_immune_to_disease(self))
			continue;
		if (g_strcmp0(props->key, LF_EFFECT_KEY_PARALYZE) == 0 &&
		    lf_effect_manager_is_immune_to_paralysis(self))
			continue;

		lf_effect_set_bundle(effect, live);

		/* absorption, reflection, resistance need a caster */
		if (caster != NULL && is_spell) {
			gint absorbed;

			if (try_absorption(self, effect, settings->target, &absorbed)) {
				total_absorbed += absorbed;
				if (lf_effect_manager_is_player(self))
					lf_effect_manager_post_message(self, LF_MAGIC_MSG_ABSORBED);
				continue;
			}
			if (!bypass_saving && try_reflection(self, bundle))
				continue;
			if (!bypass_saving && try_resistance(self, bundle))
				continue;
		}

		lf_effect_start(effect, self, caster);

		/* an on-cast chance that failed */
		if (!bypass_chance && props->support_chance &&
		    props->chance_function == LF_CHANCE_FUNCTION_ON_CAST &&
		    !lf_effect_get_chance_success(effect)) {
			if (lf_effect_manager_is_player(self) && settings->target == LF_EFFECT_TARGET_CASTER)
				lf_effect_manager_post_message(self, LF_MAGIC_MSG_EFFECT_FAILED);
			else if (lf_effect_manager_is_player(self) || show_failures)
				lf_effect_manager_post_message(self, LF_MAGIC_MSG_SAVE_VERSUS_SPELL);
			continue;
		}

		/* a new instance folded into the running incumbent */
		if (LF_IS_INCUMBENT_EFFECT(effect) &&
		    !lf_incumbent_effect_is_incumbent(LF_INCUMBENT_EFFECT(effect))) {
			g_signal_emit(self, signals[SIGNAL_BUNDLE_ASSIGNED], 0, live);
			continue;
		}

		/* a saving throw against the whole of a magnitude-less effect */
		if (!bypass_saving && !lf_effect_get_bypass_saving_throws(effect) &&
		    !props->support_magnitude && settings->target != LF_EFFECT_TARGET_CASTER &&
		    lf_magic_effect_saving_throw(effect, self->entity,
		                                 lf_effect_manager_get_random(self)) == 0) {
			if (lf_effect_manager_is_player(self) || show_failures)
				lf_effect_manager_post_message(self, LF_MAGIC_MSG_SAVE_VERSUS_SPELL);
			continue;
		}

		/* god mode keeps the player free */
		if (lf_effect_manager_is_player(self) &&
		    lf_player_get_god_mode(LF_PLAYER(self->entity)) &&
		    g_strcmp0(props->key, LF_EFFECT_KEY_PARALYZE) == 0)
			continue;

		lf_live_bundle_add_effect(live, effect);
		lf_effect_emit_hook_private(effect, LF_HOOK_EFFECT_STARTED, -1);
		lf_effect_magic_round(effect);
	}

	/* refund absorbed spell points (a self-cast spell at most its cost) */
	if (total_absorbed > 0) {
		if (caster == self->entity && self->last_cost > 0 && total_absorbed > self->last_cost)
			total_absorbed = self->last_cost;
		lf_entity_set_magicka(self->entity, lf_entity_get_magicka(self->entity) + total_absorbed);
	}

	if (lf_live_bundle_get_effect_count(live) == 0)
		return NULL;
	g_ptr_array_add(self->bundles, g_object_ref(live));
	g_signal_emit(self, signals[SIGNAL_BUNDLE_ASSIGNED], 0, live);
	return live;
}

/* --- queries --- */

guint
lf_effect_manager_get_bundle_count(LfEffectManager *self)
{
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), 0);

	return self->bundles->len;
}

LfLiveBundle *
lf_effect_manager_get_bundle(
	LfEffectManager *self,
	guint            index
){
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), NULL);

	if (index >= self->bundles->len)
		return NULL;
	return LF_LIVE_BUNDLE(g_ptr_array_index(self->bundles, index));
}

guint
lf_effect_manager_get_effect_count(LfEffectManager *self)
{
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), 0);

	count = 0;
	for (i = 0; i < self->bundles->len; i++)
		count += lf_live_bundle_get_effect_count(LF_LIVE_BUNDLE(g_ptr_array_index(self->bundles, i)));
	return count;
}

guint
lf_effect_manager_count_bundles(
	LfEffectManager *self,
	LfBundleType     bundle_type
){
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), 0);

	count = 0;
	for (i = 0; i < self->bundles->len; i++) {
		if (lf_live_bundle_get_bundle_type(LF_LIVE_BUNDLE(g_ptr_array_index(self->bundles, i))) ==
		    bundle_type)
			count++;
	}
	return count;
}

LfEffect *
lf_effect_manager_find_effect(
	LfEffectManager *self,
	const gchar     *key
){
	guint i;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), NULL);
	g_return_val_if_fail(key != NULL, NULL);

	for (i = 0; i < self->bundles->len; i++) {
		LfEffect *effect;

		effect = lf_live_bundle_find_effect(LF_LIVE_BUNDLE(g_ptr_array_index(self->bundles, i)),
		                                    key);
		if (effect != NULL)
			return effect;
	}
	return NULL;
}

gboolean
lf_effect_manager_has_effect(
	LfEffectManager *self,
	const gchar     *key
){
	return lf_effect_manager_find_effect(self, key) != NULL;
}

LfEffect *
lf_effect_manager_find_incumbent(
	LfEffectManager *self,
	const gchar     *key
){
	guint b;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), NULL);
	g_return_val_if_fail(key != NULL, NULL);

	for (b = 0; b < self->bundles->len; b++) {
		LfLiveBundle *bundle;
		guint e;

		bundle = LF_LIVE_BUNDLE(g_ptr_array_index(self->bundles, b));
		for (e = 0; e < lf_live_bundle_get_effect_count(bundle); e++) {
			LfEffect *effect;

			effect = lf_live_bundle_get_effect(bundle, e);
			if (LF_IS_INCUMBENT_EFFECT(effect) &&
			    lf_incumbent_effect_is_incumbent(LF_INCUMBENT_EFFECT(effect)) &&
			    g_strcmp0(lf_effect_get_key(effect), key) == 0)
				return effect;
		}
	}
	return NULL;
}

gboolean
lf_effect_manager_end_incumbent(
	LfEffectManager *self,
	const gchar     *key
){
	LfEffect *effect;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), FALSE);

	effect = lf_effect_manager_find_incumbent(self, key);
	if (effect == NULL)
		return FALSE;
	lf_effect_set_rounds_remaining(effect, 0);
	lf_effect_end(effect);
	return TRUE;
}

/* --- removing --- */

/* DFU RemoveBundle: every effect ends (and says so), then the bundle goes */
static void
remove_now(
	LfEffectManager *self,
	LfLiveBundle    *bundle
){
	g_autoptr(GPtrArray) effects = NULL;
	g_autoptr(LfLiveBundle) keep = NULL;
	guint i;

	keep = (LfLiveBundle *)g_object_ref(bundle);
	if (!g_ptr_array_remove(self->bundles, bundle))
		return;
	effects = snapshot_effects(bundle);
	for (i = 0; i < effects->len; i++) {
		LfEffect *effect;

		effect = LF_EFFECT(g_ptr_array_index(effects, i));
		lf_effect_end(effect);
		lf_effect_emit_hook_private(effect, LF_HOOK_EFFECT_ENDED, -1);
	}
	g_signal_emit(self, signals[SIGNAL_BUNDLE_REMOVED], 0, bundle);
}

static void
remove_pending(LfEffectManager *self)
{
	while (self->pending->len > 0) {
		g_autoptr(LfLiveBundle) bundle = NULL;

		bundle = (LfLiveBundle *)g_ptr_array_steal_index(self->pending, 0);
		remove_now(self, bundle);
	}
}

void
lf_effect_manager_remove_bundle(
	LfEffectManager *self,
	LfLiveBundle    *bundle
){
	g_return_if_fail(LF_IS_EFFECT_MANAGER(self));
	g_return_if_fail(LF_IS_LIVE_BUNDLE(bundle));

	if (self->round_depth > 0) {
		if (!g_ptr_array_find(self->pending, bundle, NULL))
			g_ptr_array_add(self->pending, g_object_ref(bundle));
		return;
	}
	remove_now(self, bundle);
}

/* removes every bundle of @bundle_type */
static void
remove_type(
	LfEffectManager *self,
	LfBundleType     bundle_type
){
	g_autoptr(GPtrArray) bundles = NULL;
	guint i;

	bundles = snapshot_bundles(self);
	for (i = 0; i < bundles->len; i++) {
		LfLiveBundle *bundle;

		bundle = LF_LIVE_BUNDLE(g_ptr_array_index(bundles, i));
		if (lf_live_bundle_get_bundle_type(bundle) == bundle_type)
			lf_effect_manager_remove_bundle(self, bundle);
	}
}

void
lf_effect_manager_clear_spell_bundles(LfEffectManager *self)
{
	g_return_if_fail(LF_IS_EFFECT_MANAGER(self));

	remove_type(self, LF_BUNDLE_TYPE_SPELL);
}

void
lf_effect_manager_clear(LfEffectManager *self)
{
	g_return_if_fail(LF_IS_EFFECT_MANAGER(self));

	g_ptr_array_set_size(self->pending, 0);
	g_ptr_array_set_size(self->bundles, 0);
	g_clear_object(&self->ready);
	g_clear_object(&self->last);
	self->ready_cost = 0;
	self->last_cost = 0;
	self->ready_no_cost = FALSE;
	self->cast_in_progress = FALSE;
	memset(self->direct_stat, 0, sizeof(self->direct_stat));
	memset(self->direct_skill, 0, sizeof(self->direct_skill));
	memset(self->direct_resist, 0, sizeof(self->direct_resist));
	memset(self->stat, 0, sizeof(self->stat));
	memset(self->stat_max, 0, sizeof(self->stat_max));
	memset(self->skill, 0, sizeof(self->skill));
	memset(self->resist, 0, sizeof(self->resist));
	g_signal_emit(self, signals[SIGNAL_READY_SPELL_CHANGED], 0);
}

/* --- ticks --- */

/* the constant state DFU's ClearConstantEffects resets */
static void
clear_constant_state(LfEffectManager *self)
{
	self->flags = 0;
	self->concealment = 0;
	memset(self->modifiers, 0, sizeof(self->modifiers));
	memset(self->resist_chance, 0, sizeof(self->resist_chance));
	memset(self->resisting, 0, sizeof(self->resisting));
}

/* DFU UpdateEntityMods: every live effect's modifiers plus the direct ones */
static void
update_mods(LfEffectManager *self)
{
	guint b;
	guint i;

	memset(self->stat, 0, sizeof(self->stat));
	memset(self->stat_max, 0, sizeof(self->stat_max));
	memset(self->skill, 0, sizeof(self->skill));
	memset(self->resist, 0, sizeof(self->resist));
	for (b = 0; b < self->bundles->len; b++) {
		LfLiveBundle *bundle;
		guint e;

		bundle = LF_LIVE_BUNDLE(g_ptr_array_index(self->bundles, b));
		for (e = 0; e < lf_live_bundle_get_effect_count(bundle); e++) {
			LfEffect *effect;

			effect = lf_live_bundle_get_effect(bundle, e);
			for (i = 0; i < LF_ATTRIBUTE_COUNT; i++) {
				self->stat[i] += lf_effect_get_stat_mod(effect, (LfAttribute)i);
				self->stat_max[i] += lf_effect_get_stat_max_mod(effect, (LfAttribute)i);
			}
			for (i = 0; i < LF_SKILL_COUNT; i++)
				self->skill[i] += lf_effect_get_skill_mod(effect, (LfSkill)i);
			for (i = 0; i < LF_RESIST_ELEMENT_COUNT; i++)
				self->resist[i] += lf_effect_get_resistance_mod(effect, (LfResistElement)i);
		}
	}
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++)
		self->stat[i] += self->direct_stat[i];
	for (i = 0; i < LF_SKILL_COUNT; i++)
		self->skill[i] += self->direct_skill[i];
	for (i = 0; i < LF_RESIST_ELEMENT_COUNT; i++)
		self->resist[i] += self->direct_resist[i];

	/* the maxima of fatigue and magicka follow live Strength, Endurance
	 * and Intelligence: recompute them when those modifiers changed */
	if (self->entity != NULL &&
	    (self->stat[LF_ATTRIBUTE_STRENGTH] != self->vital_stat[LF_ATTRIBUTE_STRENGTH] ||
	     self->stat[LF_ATTRIBUTE_ENDURANCE] != self->vital_stat[LF_ATTRIBUTE_ENDURANCE] ||
	     self->stat[LF_ATTRIBUTE_INTELLIGENCE] != self->vital_stat[LF_ATTRIBUTE_INTELLIGENCE])) {
		memcpy(self->vital_stat, self->stat, sizeof(self->vital_stat));
		lf_entity_refresh_vital_maxima_private(self->entity);
	}
}

/*
 * passive_specials_check:
 * DFU PassiveSpecialsCheck: the player always carries the
 * "Passive-Specials" effect (career specials, U5.2c); it is assigned
 * whenever it is missing and the registry knows it.
 */
static void
passive_specials_check(LfEffectManager *self)
{
	g_autoptr(LfEffectBundle) bundle = NULL;

	if (!lf_effect_manager_is_player(self) ||
	    !lf_effect_registry_has_key(lf_effect_manager_get_registry(self),
	                                LF_EFFECT_KEY_PASSIVE_SPECIALS) ||
	    lf_effect_manager_has_effect(self, LF_EFFECT_KEY_PASSIVE_SPECIALS))
		return;
	bundle = lf_effect_manager_create_bundle_for_key(self, LF_BUNDLE_TYPE_NONE,
	                                                 LF_EFFECT_KEY_PASSIVE_SPECIALS);
	lf_effect_manager_assign_bundle(self, bundle, LF_ASSIGN_FLAGS_BYPASS_SAVING_THROWS);
}

/*
 * auto_cast:
 * DFU Update's casting: a player's caster-only spell or a spell without
 * casting animation goes at once (instantCast); an enemy's ready spell
 * always does.
 */
static void
auto_cast(LfEffectManager *self)
{
	g_autoptr(GError) error = NULL;
	LfEffectBundleSettings *settings;

	if (self->ready == NULL || self->cast_in_progress)
		return;
	settings = lf_effect_bundle_get_settings(self->ready);
	if (lf_effect_manager_is_player(self) && settings->target != LF_EFFECT_TARGET_CASTER &&
	    !settings->no_casting_anims)
		return;
	if (!lf_effect_manager_cast_ready_spell(self, &error)) {
		g_debug("magic: %s could not cast '%s': %s", lf_entity_get_name(self->entity),
		        settings->name != NULL ? settings->name : "", error->message);
		/* never retry every tick: a refused automatic cast is dropped */
		if (!self->cast_in_progress)
			lf_effect_manager_abort_ready_spell(self);
	}
}

void
lf_effect_manager_update(
	LfEffectManager *self,
	gdouble          delta
){
	g_autoptr(GPtrArray) bundles = NULL;
	gint max_magicka;
	guint b;
	guint i;

	g_return_if_fail(LF_IS_EFFECT_MANAGER(self));

	(void)delta;
	if (self->entity == NULL)
		return;
	remove_pending(self);

	/* --- DFU DoConstantEffects --- */
	clear_constant_state(self);
	if (!lf_entity_is_dead(self->entity)) {
		bundles = snapshot_bundles(self);
		for (b = 0; b < bundles->len; b++) {
			g_autoptr(GPtrArray) effects = NULL;

			effects = snapshot_effects(LF_LIVE_BUNDLE(g_ptr_array_index(bundles, b)));
			for (i = 0; i < effects->len; i++) {
				LfEffect *effect;

				effect = LF_EFFECT(g_ptr_array_index(effects, i));
				if (!lf_effect_has_ended(effect))
					lf_effect_constant_effect(effect);
			}
		}
	}
	max_magicka = lf_entity_get_max_magicka(self->entity);
	if (lf_entity_get_magicka(self->entity) > max_magicka)
		lf_entity_set_magicka(self->entity, max_magicka);

	/* --- DFU UpdateEntityMods: a live attribute at 0 kills (through
	 * SetHealth(0), which the player's god mode refuses) --- */
	update_mods(self);
	if (self->bundles->len > 0 && !lf_entity_is_dead(self->entity) &&
	    !(LF_IS_PLAYER(self->entity) && lf_player_get_god_mode(LF_PLAYER(self->entity)))) {
		for (i = 0; i < LF_ATTRIBUTE_COUNT; i++) {
			if (lf_entity_get_attribute(self->entity, (LfAttribute)i) == 0) {
				lf_entity_die(self->entity, NULL);
				break;
			}
		}
	}

	if (!lf_entity_is_dead(self->entity)) {
		passive_specials_check(self);
		auto_cast(self);
	}
}

/* the host's equipment holds @item */
static gboolean
item_equipped(
	LfEffectManager *self,
	LfItem          *item
){
	return lf_equip_table_get_slot(lf_entity_get_equipment(self->entity), item) !=
	       LF_EQUIP_SLOT_NONE;
}

void
lf_effect_manager_magic_round(LfEffectManager *self)
{
	g_autoptr(GPtrArray) bundles = NULL;
	guint b;

	g_return_if_fail(LF_IS_EFFECT_MANAGER(self));

	memset(self->direct_stat, 0, sizeof(self->direct_stat));
	memset(self->direct_skill, 0, sizeof(self->direct_skill));
	memset(self->direct_resist, 0, sizeof(self->direct_resist));
	if (self->entity == NULL || self->bundles->len == 0 || lf_entity_is_dead(self->entity))
		return;

	self->round_depth++;
	bundles = snapshot_bundles(self);
	for (b = 0; b < bundles->len; b++) {
		g_autoptr(GPtrArray) effects = NULL;
		LfLiveBundle *bundle;
		LfItem *item;
		gboolean remaining;
		guint e;

		bundle = LF_LIVE_BUNDLE(g_ptr_array_index(bundles, b));
		item = lf_live_bundle_get_from_equipped_item(bundle);
		remaining = FALSE;
		effects = snapshot_effects(bundle);
		for (e = 0; e < effects->len; e++) {
			LfEffect *effect;

			effect = LF_EFFECT(g_ptr_array_index(effects, e));
			remaining = remaining || lf_effect_get_rounds_remaining(effect) > 0;
			if (lf_effect_get_rounds_remaining(effect) > 0 || item != NULL)
				lf_effect_magic_round(effect);
			else if (lf_effect_get_properties(effect)->support_duration)
				lf_effect_end(effect);
		}
		/* a held item's bundle lives while the item stays equipped */
		if (item != NULL && item_equipped(self, item))
			remaining = TRUE;
		if (!remaining)
			lf_effect_manager_remove_bundle(self, bundle);
	}
	self->round_depth--;
	if (self->round_depth == 0)
		remove_pending(self);
}

/* --- summed modifiers --- */

gint
lf_effect_manager_get_stat_mod(
	LfEffectManager *self,
	LfAttribute      attribute
){
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), 0);

	return (guint)attribute < LF_ATTRIBUTE_COUNT ? self->stat[attribute] : 0;
}

gint
lf_effect_manager_get_stat_max_mod(
	LfEffectManager *self,
	LfAttribute      attribute
){
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), 0);

	return (guint)attribute < LF_ATTRIBUTE_COUNT ? self->stat_max[attribute] : 0;
}

gint
lf_effect_manager_get_skill_mod(
	LfEffectManager *self,
	LfSkill          skill
){
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), 0);

	return skill >= 0 && skill < LF_SKILL_COUNT ? self->skill[skill] : 0;
}

gint
lf_effect_manager_get_resistance_mod(
	LfEffectManager *self,
	LfResistElement  element
){
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), 0);

	return (guint)element < LF_RESIST_ELEMENT_COUNT ? self->resist[element] : 0;
}

void
lf_effect_manager_merge_direct_stat_mods(
	LfEffectManager *self,
	const gint      *mods
){
	guint i;

	g_return_if_fail(LF_IS_EFFECT_MANAGER(self));
	g_return_if_fail(mods != NULL);

	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++)
		self->direct_stat[i] += mods[i];
}

void
lf_effect_manager_merge_direct_skill_mods(
	LfEffectManager *self,
	const gint      *mods
){
	guint i;

	g_return_if_fail(LF_IS_EFFECT_MANAGER(self));
	g_return_if_fail(mods != NULL);

	for (i = 0; i < LF_SKILL_COUNT; i++)
		self->direct_skill[i] += mods[i];
}

void
lf_effect_manager_merge_direct_resistance_mods(
	LfEffectManager *self,
	const gint      *mods
){
	guint i;

	g_return_if_fail(LF_IS_EFFECT_MANAGER(self));
	g_return_if_fail(mods != NULL);

	for (i = 0; i < LF_RESIST_ELEMENT_COUNT; i++) {
		self->direct_resist[i] += mods[i];
		/* live now too: the next tick's update would be a frame late */
		self->resist[i] += mods[i];
	}
}

/* --- constant state --- */

guint
lf_effect_manager_get_flags(LfEffectManager *self)
{
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), 0);

	return self->flags;
}

gboolean
lf_effect_manager_has_flag(
	LfEffectManager     *self,
	LfEntityEffectFlags  flag
){
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), FALSE);

	return (self->flags & (guint)flag) != 0;
}

void
lf_effect_manager_set_flag(
	LfEffectManager     *self,
	LfEntityEffectFlags  flag,
	gboolean             enabled
){
	g_return_if_fail(LF_IS_EFFECT_MANAGER(self));

	if (enabled)
		self->flags |= (guint)flag;
	else
		self->flags &= ~(guint)flag;
}

guint
lf_effect_manager_get_concealment(LfEffectManager *self)
{
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), 0);

	return self->concealment;
}

void
lf_effect_manager_add_concealment(
	LfEffectManager *self,
	LfConcealment    concealment
){
	g_return_if_fail(LF_IS_EFFECT_MANAGER(self));

	self->concealment |= (guint)concealment;
}

gint
lf_effect_manager_get_modifier(
	LfEffectManager  *self,
	LfEffectModifier  modifier
){
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), 0);

	return (guint)modifier < LF_EFFECT_MODIFIER_COUNT ? self->modifiers[modifier] : 0;
}

/* the health limiter keeps the lowest positive cap, the rest add up */
void
lf_effect_manager_change_modifier(
	LfEffectManager  *self,
	LfEffectModifier  modifier,
	gint              amount
){
	g_return_if_fail(LF_IS_EFFECT_MANAGER(self));

	if ((guint)modifier >= LF_EFFECT_MODIFIER_COUNT)
		return;
	if (modifier == LF_EFFECT_MODIFIER_MAX_HEALTH_LIMITER) {
		if (amount > 0 && (self->modifiers[modifier] == 0 || amount < self->modifiers[modifier]))
			self->modifiers[modifier] = amount;
		return;
	}
	self->modifiers[modifier] += amount;
}

void
lf_effect_manager_set_resistance_chance(
	LfEffectManager *self,
	LfResistElement  element,
	gint             chance
){
	g_return_if_fail(LF_IS_EFFECT_MANAGER(self));

	if ((guint)element >= LF_RESIST_ELEMENT_COUNT)
		return;
	self->resisting[element] = TRUE;
	self->resist_chance[element] = chance;
}

gint
lf_effect_manager_get_resistance_chance(
	LfEffectManager *self,
	LfResistElement  element
){
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), 0);

	return (guint)element < LF_RESIST_ELEMENT_COUNT && self->resisting[element]
	       ? self->resist_chance[element] : 0;
}

gboolean
lf_effect_manager_is_resisting(
	LfEffectManager *self,
	LfResistElement  element
){
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), FALSE);

	return (guint)element < LF_RESIST_ELEMENT_COUNT && self->resisting[element];
}

/* --- attributes and cures --- */

/* DFU HealAttribute: across effects until the amount is used */
void
lf_effect_manager_heal_attribute(
	LfEffectManager *self,
	LfAttribute      attribute,
	gint             amount
){
	gint remaining;
	guint b;

	g_return_if_fail(LF_IS_EFFECT_MANAGER(self));

	if (amount < 0 || (guint)attribute >= LF_ATTRIBUTE_COUNT)
		return;
	remaining = amount;
	for (b = 0; b < self->bundles->len; b++) {
		LfLiveBundle *bundle;
		guint e;

		bundle = LF_LIVE_BUNDLE(g_ptr_array_index(self->bundles, b));
		for (e = 0; e < lf_live_bundle_get_effect_count(bundle); e++) {
			LfEffect *effect;
			gint damage;

			effect = lf_live_bundle_get_effect(bundle, e);
			damage = -lf_effect_get_stat_mod(effect, attribute);
			if (damage <= 0)
				continue;
			if (remaining > damage) {
				lf_effect_heal_attribute_damage(effect, attribute, damage);
				remaining -= damage;
			} else {
				lf_effect_heal_attribute_damage(effect, attribute, remaining);
				return;
			}
		}
	}
}

void
lf_effect_manager_cure_all_attributes(LfEffectManager *self)
{
	guint b;
	guint e;

	g_return_if_fail(LF_IS_EFFECT_MANAGER(self));

	for (b = 0; b < self->bundles->len; b++) {
		LfLiveBundle *bundle;

		bundle = LF_LIVE_BUNDLE(g_ptr_array_index(self->bundles, b));
		for (e = 0; e < lf_live_bundle_get_effect_count(bundle); e++)
			lf_effect_cure_attribute_damage(lf_live_bundle_get_effect(bundle, e));
	}
}

void
lf_effect_manager_cure_all_skills(LfEffectManager *self)
{
	guint b;
	guint e;

	g_return_if_fail(LF_IS_EFFECT_MANAGER(self));

	for (b = 0; b < self->bundles->len; b++) {
		LfLiveBundle *bundle;

		bundle = LF_LIVE_BUNDLE(g_ptr_array_index(self->bundles, b));
		for (e = 0; e < lf_live_bundle_get_effect_count(bundle); e++)
			lf_effect_cure_skill_damage(lf_live_bundle_get_effect(bundle, e));
	}
}

gboolean
lf_effect_manager_has_damaged_attributes(LfEffectManager *self)
{
	guint b;
	guint e;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), FALSE);

	for (b = 0; b < self->bundles->len; b++) {
		LfLiveBundle *bundle;

		bundle = LF_LIVE_BUNDLE(g_ptr_array_index(self->bundles, b));
		for (e = 0; e < lf_live_bundle_get_effect_count(bundle); e++) {
			if (!lf_effect_all_attributes_healed(lf_live_bundle_get_effect(bundle, e)))
				return TRUE;
		}
	}
	return FALSE;
}

gboolean
lf_effect_manager_has_damaged_skills(LfEffectManager *self)
{
	guint b;
	guint e;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), FALSE);

	for (b = 0; b < self->bundles->len; b++) {
		LfLiveBundle *bundle;

		bundle = LF_LIVE_BUNDLE(g_ptr_array_index(self->bundles, b));
		for (e = 0; e < lf_live_bundle_get_effect_count(bundle); e++) {
			if (!lf_effect_all_skills_healed(lf_live_bundle_get_effect(bundle, e)))
				return TRUE;
		}
	}
	return FALSE;
}

/*
 * race_immune:
 * DFU: a player whose race is immune is hard immune unless the career
 * has a low tolerance or critical weakness to it.
 */
static gboolean
race_immune(
	LfEffectManager *self,
	LfResistance     resistance
){
	g_autoptr(LfRaceTemplate) race = NULL;
	LfTolerance tolerance;

	if (!lf_effect_manager_is_player(self))
		return FALSE;
	race = lf_race_template_lookup(lf_tables_get_default(),
	                               lf_player_get_race(LF_PLAYER(self->entity)), NULL);
	if (race == NULL || (race->immunity_flags & LF_FORMULAS_EFFECT_FLAG(resistance)) == 0)
		return FALSE;
	tolerance = lf_entity_get_tolerance(self->entity, resistance);
	return tolerance != LF_TOLERANCE_LOW_TOLERANCE && tolerance != LF_TOLERANCE_CRITICAL_WEAKNESS;
}

gboolean
lf_effect_manager_is_immune_to_disease(LfEffectManager *self)
{
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), FALSE);

	if (self->entity == NULL)
		return FALSE;
	if (lf_entity_get_tolerance(self->entity, LF_RESISTANCE_DISEASE) == LF_TOLERANCE_IMMUNE ||
	    (self->flags & LF_ENTITY_EFFECT_FLAGS_IMMUNE_DISEASE) != 0)
		return TRUE;
	return race_immune(self, LF_RESISTANCE_DISEASE);
}

gboolean
lf_effect_manager_is_immune_to_paralysis(LfEffectManager *self)
{
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), FALSE);

	if (self->entity == NULL)
		return FALSE;
	if (lf_entity_get_tolerance(self->entity, LF_RESISTANCE_PARALYSIS) == LF_TOLERANCE_IMMUNE ||
	    (self->flags & LF_ENTITY_EFFECT_FLAGS_IMMUNE_PARALYSIS) != 0)
		return TRUE;
	return race_immune(self, LF_RESISTANCE_PARALYSIS);
}

LfEffectBundle *
lf_effect_manager_create_bundle_for_key(
	LfEffectManager *self,
	LfBundleType     bundle_type,
	const gchar     *key
){
	g_autoptr(LfEffectBundleSettings) settings = NULL;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), NULL);
	g_return_val_if_fail(key != NULL, NULL);

	settings = lf_effect_bundle_settings_new(bundle_type, LF_EFFECT_TARGET_CASTER,
	                                         LF_EFFECT_ELEMENT_MAGIC);
	lf_effect_bundle_settings_add_effect(settings, key, NULL);
	return lf_effect_bundle_new(settings, self->entity);
}

LfEffectBundle *
lf_effect_manager_create_disease(
	LfEffectManager *self,
	LfDisease        disease
){
	const gchar *key;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), NULL);

	key = lf_disease_get_effect_key(disease);
	g_return_val_if_fail(key != NULL, NULL);
	return lf_effect_manager_create_bundle_for_key(self, LF_BUNDLE_TYPE_DISEASE, key);
}

gboolean
lf_effect_manager_cure_disease(
	LfEffectManager *self,
	LfDisease        disease
){
	g_autoptr(GPtrArray) bundles = NULL;
	const gchar *key;
	gboolean found;
	guint i;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), FALSE);

	key = lf_disease_get_effect_key(disease);
	if (key == NULL)
		return FALSE;
	found = FALSE;
	bundles = snapshot_bundles(self);
	for (i = 0; i < bundles->len; i++) {
		LfLiveBundle *bundle;

		bundle = LF_LIVE_BUNDLE(g_ptr_array_index(bundles, i));
		if (lf_live_bundle_get_bundle_type(bundle) == LF_BUNDLE_TYPE_DISEASE &&
		    lf_live_bundle_find_effect(bundle, key) != NULL) {
			lf_effect_manager_remove_bundle(self, bundle);
			found = TRUE;
		}
	}
	return found;
}

void
lf_effect_manager_cure_all_diseases(LfEffectManager *self)
{
	g_return_if_fail(LF_IS_EFFECT_MANAGER(self));

	remove_type(self, LF_BUNDLE_TYPE_DISEASE);
}

void
lf_effect_manager_cure_all_poisons(LfEffectManager *self)
{
	g_return_if_fail(LF_IS_EFFECT_MANAGER(self));

	remove_type(self, LF_BUNDLE_TYPE_POISON);
}

void
lf_effect_manager_cure_all(LfEffectManager *self)
{
	g_return_if_fail(LF_IS_EFFECT_MANAGER(self));

	if (self->entity != NULL) {
		lf_entity_set_health(self->entity, lf_entity_get_max_health(self->entity));
		lf_entity_set_fatigue(self->entity, lf_entity_get_max_fatigue(self->entity));
		lf_entity_set_magicka(self->entity, lf_entity_get_max_magicka(self->entity));
	}
	lf_effect_manager_cure_all_poisons(self);
	lf_effect_manager_cure_all_diseases(self);
	lf_effect_manager_cure_all_attributes(self);
	lf_effect_manager_cure_all_skills(self);
}

gboolean
lf_effect_manager_has_vampirism(LfEffectManager *self)
{
	return lf_effect_manager_has_effect(self, LF_EFFECT_KEY_VAMPIRISM_CURSE);
}

gboolean
lf_effect_manager_has_lycanthropy(LfEffectManager *self)
{
	return lf_effect_manager_has_effect(self, LF_EFFECT_KEY_LYCANTHROPY_CURSE);
}

/* --- saves --- */

GVariant *
lf_effect_manager_save_state(LfEffectManager *self)
{
	GVariantBuilder bundles;
	guint b;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), NULL);

	g_variant_builder_init(&bundles, G_VARIANT_TYPE("aa{sv}"));
	for (b = 0; b < self->bundles->len; b++) {
		LfLiveBundle *bundle;
		GVariantBuilder dict;
		GVariantBuilder effects;
		LfItem *item;
		gint kind;
		guint e;

		bundle = LF_LIVE_BUNDLE(g_ptr_array_index(self->bundles, b));
		if (g_ptr_array_find(self->pending, bundle, NULL))
			continue;
		g_variant_builder_init(&effects, G_VARIANT_TYPE("aa{sv}"));
		for (e = 0; e < lf_live_bundle_get_effect_count(bundle); e++) {
			g_autoptr(GVariant) state = NULL;

			state = lf_effect_save_state(lf_live_bundle_get_effect(bundle, e));
			g_variant_builder_add_value(&effects, state);
		}

		g_variant_builder_init(&dict, G_VARIANT_TYPE_VARDICT);
		g_variant_builder_add(&dict, "{sv}", "version", g_variant_new_int32(1));
		g_variant_builder_add(&dict, "{sv}", "type",
		                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_BUNDLE_TYPE,
		                              (gint)lf_live_bundle_get_bundle_type(bundle))));
		g_variant_builder_add(&dict, "{sv}", "target",
		                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_EFFECT_TARGET,
		                              (gint)lf_live_bundle_get_target(bundle))));
		g_variant_builder_add(&dict, "{sv}", "element",
		                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_EFFECT_ELEMENT,
		                              (gint)lf_live_bundle_get_element(bundle))));
		g_variant_builder_add(&dict, "{sv}", "runtime-flags",
		                      g_variant_new_uint32(lf_live_bundle_get_runtime_flags(bundle)));
		g_variant_builder_add(&dict, "{sv}", "name",
		                      g_variant_new_string(lf_live_bundle_get_name(bundle)));
		g_variant_builder_add(&dict, "{sv}", "icon",
		                      g_variant_new_int32(lf_live_bundle_get_icon_index(bundle)));
		kind = lf_live_bundle_get_caster_kind_private(bundle);
		if (kind >= 0)
			g_variant_builder_add(&dict, "{sv}", "caster-kind",
			                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_ENTITY_KIND, kind)));
		g_variant_builder_add(&dict, "{sv}", "caster-load-id",
		                      g_variant_new_uint64(lf_live_bundle_get_caster_load_id(bundle)));
		item = lf_live_bundle_get_from_equipped_item(bundle);
		g_variant_builder_add(&dict, "{sv}", "from-item",
		                      g_variant_new_uint64(item != NULL ? lf_item_get_uid(item) : 0));
		item = lf_live_bundle_get_cast_by_item(bundle);
		g_variant_builder_add(&dict, "{sv}", "cast-by-item",
		                      g_variant_new_uint64(item != NULL ? lf_item_get_uid(item) : 0));
		g_variant_builder_add(&dict, "{sv}", "effects", g_variant_builder_end(&effects));
		g_variant_builder_add_value(&bundles, g_variant_builder_end(&dict));
	}
	return g_variant_ref_sink(g_variant_builder_end(&bundles));
}

/* the entity with @load_id: the player, or one of the session's entities */
static LfEntity *
resolve_caster(
	LfEffectManager *self,
	guint64          load_id
){
	LfPlayer *player;

	if (load_id == 0 || self->session == NULL)
		return NULL;
	player = lf_session_get_player(self->session);
	if (player != NULL && lf_entity_get_load_id(LF_ENTITY(player)) == load_id)
		return LF_ENTITY(player);
	if (lf_session_get_entities(self->session) != NULL)
		return lf_entity_manager_find(lf_session_get_entities(self->session), load_id);
	return NULL;
}

/* checks one bundle state completely; FALSE with @error */
static gboolean
validate_bundle_state(
	GVariant  *state,
	GError   **error
){
	g_autoptr(GVariant) effects = NULL;
	const gchar *nick;
	gint value;
	gsize i;

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "effects state: a bundle is no a{sv}");
		return FALSE;
	}
	if (!g_variant_lookup(state, "type", "&s", &nick) ||
	    !lf_enum_from_nick(LF_TYPE_BUNDLE_TYPE, nick, &value) ||
	    !g_variant_lookup(state, "target", "&s", &nick) ||
	    !lf_enum_from_nick(LF_TYPE_EFFECT_TARGET, nick, &value) ||
	    !g_variant_lookup(state, "element", "&s", &nick) ||
	    !lf_enum_from_nick(LF_TYPE_EFFECT_ELEMENT, nick, &value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "effects state: a bundle has a bad type, target or element");
		return FALSE;
	}
	if (g_variant_lookup(state, "caster-kind", "&s", &nick) &&
	    !lf_enum_from_nick(LF_TYPE_ENTITY_KIND, nick, &value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "effects state: unknown caster kind '%s'", nick);
		return FALSE;
	}
	effects = g_variant_lookup_value(state, "effects", G_VARIANT_TYPE("aa{sv}"));
	if (effects == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "effects state: a bundle has no effects");
		return FALSE;
	}
	for (i = 0; i < g_variant_n_children(effects); i++) {
		g_autoptr(GVariant) effect = NULL;
		g_autoptr(GVariant) settings = NULL;
		LfEffectSettings check;

		effect = g_variant_get_child_value(effects, i);
		settings = g_variant_lookup_value(effect, "settings", NULL);
		if (lf_effect_state_get_key(effect) == NULL ||
		    !lf_effect_settings_from_variant(&check, settings)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "effects state: an effect has no key or bad settings");
			return FALSE;
		}
	}
	return TRUE;
}

/* builds one validated bundle state into a live bundle (NULL when no
 * effect could be instantiated) */
static LfLiveBundle *
build_bundle(
	LfEffectManager *self,
	GVariant        *state
){
	g_autoptr(LfEffectBundleSettings) settings = NULL;
	g_autoptr(GVariant) effects = NULL;
	LfLiveBundle *live;
	LfEffectRegistry *registry;
	LfEntity *caster;
	const gchar *nick;
	const gchar *name;
	guint64 load_id;
	guint64 uid;
	gint value;
	gint kind;
	gsize i;

	/* the shared fields through a temporary settings record */
	g_variant_lookup(state, "type", "&s", &nick);
	lf_enum_from_nick(LF_TYPE_BUNDLE_TYPE, nick, &value);
	settings = lf_effect_bundle_settings_new((LfBundleType)value, LF_EFFECT_TARGET_CASTER,
	                                         LF_EFFECT_ELEMENT_MAGIC);
	g_variant_lookup(state, "target", "&s", &nick);
	lf_enum_from_nick(LF_TYPE_EFFECT_TARGET, nick, &value);
	settings->target = (LfEffectTarget)value;
	g_variant_lookup(state, "element", "&s", &nick);
	lf_enum_from_nick(LF_TYPE_EFFECT_ELEMENT, nick, &value);
	settings->element = (LfEffectElement)value;
	(void)g_variant_lookup(state, "runtime-flags", "u", &settings->runtime_flags);
	if (g_variant_lookup(state, "name", "&s", &name))
		lf_effect_bundle_settings_set_name(settings, name);
	(void)g_variant_lookup(state, "icon", "i", &settings->icon_index);

	load_id = 0;
	(void)g_variant_lookup(state, "caster-load-id", "t", &load_id);
	caster = resolve_caster(self, load_id);
	live = lf_live_bundle_new(settings, NULL);
	kind = -1;
	if (g_variant_lookup(state, "caster-kind", "&s", &nick))
		lf_enum_from_nick(LF_TYPE_ENTITY_KIND, nick, &kind);
	lf_live_bundle_set_caster_info_private(live, caster, kind, load_id);

	/* items are found in the host's inventory by uid */
	if (g_variant_lookup(state, "from-item", "t", &uid) && uid != 0)
		lf_live_bundle_set_from_equipped_item(live,
			lf_item_collection_find(lf_entity_get_items(self->entity), uid));
	if (g_variant_lookup(state, "cast-by-item", "t", &uid) && uid != 0)
		lf_live_bundle_set_cast_by_item(live,
			lf_item_collection_find(lf_entity_get_items(self->entity), uid));

	registry = lf_effect_manager_get_registry(self);
	effects = g_variant_lookup_value(state, "effects", G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < g_variant_n_children(effects); i++) {
		g_autoptr(GVariant) effect_state = NULL;
		g_autoptr(GVariant) values = NULL;
		g_autoptr(LfEffect) effect = NULL;
		LfEffectSettings effect_settings;
		const gchar *key;
		gint classic_param;
		const gchar *custom_param;

		effect_state = g_variant_get_child_value(effects, i);
		key = lf_effect_state_get_key(effect_state);
		values = g_variant_lookup_value(effect_state, "settings", NULL);
		lf_effect_settings_from_variant(&effect_settings, values);
		effect = lf_effect_registry_instantiate(registry, key, &effect_settings);
		if (effect == NULL) {
			g_warning("magic: saved effect '%s' is not registered: dropped", key);
			continue;
		}
		if (g_variant_lookup(effect_state, "enchantment-param", "(i&s)", &classic_param,
		                     &custom_param)) {
			g_autoptr(LfEnchantmentParam) param = NULL;

			param = lf_enchantment_param_new(classic_param,
			                                 custom_param[0] != '\0' ? custom_param : NULL);
			lf_effect_set_enchantment_param(effect, param);
		}
		lf_effect_set_bundle(effect, live);
		lf_effect_resume(effect, effect_state, self, caster);
		lf_live_bundle_add_effect(live, effect);
	}
	if (lf_live_bundle_get_effect_count(live) == 0) {
		g_object_unref(live);
		return NULL;
	}
	return live;
}

gboolean
lf_effect_manager_restore_state(
	LfEffectManager  *self,
	GVariant         *state,
	GError          **error
){
	g_autoptr(GPtrArray) built = NULL;
	gsize i;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE("aa{sv}"))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "effects state: expected aa{sv}, got %s", g_variant_get_type_string(state));
		return FALSE;
	}
	for (i = 0; i < g_variant_n_children(state); i++) {
		g_autoptr(GVariant) bundle = NULL;

		bundle = g_variant_get_child_value(state, i);
		if (!validate_bundle_state(bundle, error))
			return FALSE;
	}
	if (self->entity == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the host is gone");
		return FALSE;
	}

	/* replace: the old bundles go without ending (a load is no cure) */
	lf_effect_manager_clear(self);
	built = g_ptr_array_new_with_free_func(g_object_unref);
	for (i = 0; i < g_variant_n_children(state); i++) {
		g_autoptr(GVariant) bundle = NULL;
		LfLiveBundle *live;

		bundle = g_variant_get_child_value(state, i);
		live = build_bundle(self, bundle);
		if (live != NULL)
			g_ptr_array_add(built, live);
	}
	for (i = 0; i < built->len; i++) {
		LfLiveBundle *live;

		live = LF_LIVE_BUNDLE(g_ptr_array_index(built, i));
		g_ptr_array_add(self->bundles, g_object_ref(live));
		g_signal_emit(self, signals[SIGNAL_BUNDLE_ASSIGNED], 0, live);
	}
	update_mods(self);
	return TRUE;
}

/* --- keys --- */

const gchar *
lf_disease_get_effect_key(LfDisease disease)
{
	static const gchar *const keys[] = {
		"Disease-WitchesPox", "Disease-Plague", "Disease-YellowFever", "Disease-StomachRot",
		"Disease-Consumption", "Disease-BrainFever", "Disease-SwampRot",
		"Disease-CalironsCurse", "Disease-Cholera", "Disease-Leprosy", "Disease-WoundRot",
		"Disease-RedDeath", "Disease-BloodRot", "Disease-TyphoidFever", "Disease-Dementia",
		"Disease-Chrondiasis", "Disease-WizardFever"
	};

	if (disease < 0 || (gint)disease >= (gint)G_N_ELEMENTS(keys))
		return NULL;
	return keys[disease];
}

const gchar *
lf_poison_get_effect_key(LfPoison poison)
{
	static const gchar *const keys[] = {
		"Poison-Nux_Vomica", "Poison-Arsenic", "Poison-Moonseed", "Poison-Drothweed",
		"Poison-Somnalius", "Poison-Pyrrhic_Acid", "Poison-Magebane", "Poison-Thyrwort",
		"Poison-Indulcet", "Poison-Sursum", "Poison-Quaesto_Vil", "Poison-Aegrotat"
	};
	gint index;

	index = (gint)poison - (gint)LF_POISON_NUX_VOMICA;
	if (index < 0 || index >= (gint)G_N_ELEMENTS(keys))
		return NULL;
	return keys[index];
}
