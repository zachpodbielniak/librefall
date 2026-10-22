/*
 * lf-effects-mysticism.c - the Mysticism effects
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U5.2b (m5-effects-b).  Ports of Daggerfall Unity's
 * Game/MagicAndEffects/Effects/Mysticism (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop, https://github.com/Interkarma/daggerfall-unity):
 * ComprehendLanguages.cs, CreateItem.cs, DispelDaedra.cs, DispelMagic.cs,
 * DispelUndead.cs, Lock.cs, Open.cs, Silence.cs, SoulTrap.cs,
 * Teleport.cs.
 *
 * DFU opens a window from Create Item, Dispel Magic and Teleport (and
 * Identify, Thaumaturgy) and waits for the player.  librefall keeps the
 * choice on the effect (the private LfChoiceEffect base below): the UI
 * or a script finds it with lf_effects_find_choice() and answers with
 * lf_effects_choose(); the effect stays alive while it waits.
 *
 * Teleport's anchor lives in the effect that set it (DFU keeps it in
 * PlayerEntity.AnchorPosition): that effect keeps one round, saves the
 * anchor with the player's effects and ends when the player teleports
 * or sets a new anchor.  Conjured items (Create Item) vanish when their
 * effect ends instead of carrying a disappearance time.  See
 * docs/magic/mysticism.org.
 */

#include "librefall.h"
#include "magic/effects/lf-effects-b-private.h"
#include "magic/effects/lf-effects-c-private.h"
#include "items/lf-items-private.h"

#include <math.h>
#include <string.h>

/* lf-item-builder materials (DFU ArmorMaterialTypes / WeaponMaterialTypes) */
#define ARMOR_LEATHER  (0x0000)
#define ARMOR_CHAIN    (0x0100)
#define ARMOR_STEEL    (0x0201)
#define WEAPON_STEEL   (0x0001)

/* DFU item template indices (ItemEnums.cs) */
#define TEMPLATE_AMULET     (133)
#define TEMPLATE_SOUL_TRAP  (274)

/* DFU ArtifactsSubTypes: the special artifact effect parameters */
#define ARTIFACT_AZURAS_STAR   (9)
#define ARTIFACT_SKELETONS_KEY (21)

/* ================================================================== */
/* LfChoiceEffect                                                      */

typedef struct {
	gboolean pending;
} LfChoiceEffectPrivate;

G_DEFINE_ABSTRACT_TYPE_WITH_PRIVATE(LfChoiceEffect, lf_choice_effect, LF_TYPE_EFFECT)

static LfChoiceEffectPrivate *
choice_priv(LfChoiceEffect *self)
{
	return (LfChoiceEffectPrivate *)lf_choice_effect_get_instance_private(self);
}

void
lf_choice_effect_set_pending(
	LfChoiceEffect *self,
	gboolean        pending
){
	choice_priv(self)->pending = pending;
	/* a waiting effect keeps its bundle alive */
	if (pending && lf_effect_get_rounds_remaining(LF_EFFECT(self)) < 1)
		lf_effect_set_rounds_remaining(LF_EFFECT(self), 1);
}

gboolean
lf_choice_effect_is_pending(LfChoiceEffect *self)
{
	return choice_priv(self)->pending;
}

/* while waiting the last round is never taken */
static gint
choice_remove_round(LfEffect *effect)
{
	if (choice_priv(LF_CHOICE_EFFECT(effect))->pending &&
	    lf_effect_get_rounds_remaining(effect) <= 1)
		return lf_effect_get_rounds_remaining(effect);
	return LF_EFFECT_CLASS(lf_choice_effect_parent_class)->remove_round(effect);
}

static void
choice_end(LfEffect *effect)
{
	choice_priv(LF_CHOICE_EFFECT(effect))->pending = FALSE;
	LF_EFFECT_CLASS(lf_choice_effect_parent_class)->end(effect);
}

static GPtrArray *
choice_real_get_choices(LfChoiceEffect *self)
{
	(void)self;
	return g_ptr_array_new_with_free_func(g_free);
}

static gboolean
choice_real_choose(
	LfChoiceEffect  *self,
	guint            index,
	GError         **error
){
	(void)self;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no choice %u", index);
	return FALSE;
}

/* closing the prompt lets the effect expire */
static void
choice_real_cancel(LfChoiceEffect *self)
{
	choice_priv(self)->pending = FALSE;
	if (!lf_effect_get_properties(LF_EFFECT(self))->support_duration)
		lf_effect_set_rounds_remaining(LF_EFFECT(self), 0);
}

static void
lf_choice_effect_class_init(LfChoiceEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->remove_round = choice_remove_round;
	LF_EFFECT_CLASS(klass)->end = choice_end;
	klass->get_choices = choice_real_get_choices;
	klass->choose = choice_real_choose;
	klass->cancel = choice_real_cancel;
}

static void
lf_choice_effect_init(LfChoiceEffect *self)
{
	choice_priv(self)->pending = FALSE;
}

/* --- the public choice API --- */

LfEffect *
lf_effects_find_choice(LfEffectManager *manager)
{
	guint b;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), NULL);

	for (b = 0; b < lf_effect_manager_get_bundle_count(manager); b++) {
		LfLiveBundle *bundle;
		guint e;

		bundle = lf_effect_manager_get_bundle(manager, b);
		for (e = 0; e < lf_live_bundle_get_effect_count(bundle); e++) {
			LfEffect *effect;

			effect = lf_live_bundle_get_effect(bundle, e);
			if (LF_IS_CHOICE_EFFECT(effect) && !lf_effect_has_ended(effect) &&
			    choice_priv(LF_CHOICE_EFFECT(effect))->pending)
				return effect;
		}
	}
	return NULL;
}

guint
lf_effects_get_choice_count(LfEffect *effect)
{
	g_autoptr(GPtrArray) choices = NULL;

	g_return_val_if_fail(LF_IS_EFFECT(effect), 0);

	if (!LF_IS_CHOICE_EFFECT(effect) || !choice_priv(LF_CHOICE_EFFECT(effect))->pending)
		return 0;
	choices = LF_CHOICE_EFFECT_GET_CLASS(effect)->get_choices(LF_CHOICE_EFFECT(effect));
	return choices->len;
}

gchar *
lf_effects_get_choice_label(
	LfEffect *effect,
	guint     index
){
	g_autoptr(GPtrArray) choices = NULL;

	g_return_val_if_fail(LF_IS_EFFECT(effect), NULL);

	if (!LF_IS_CHOICE_EFFECT(effect) || !choice_priv(LF_CHOICE_EFFECT(effect))->pending)
		return NULL;
	choices = LF_CHOICE_EFFECT_GET_CLASS(effect)->get_choices(LF_CHOICE_EFFECT(effect));
	if (index >= choices->len)
		return NULL;
	return g_strdup((const gchar *)g_ptr_array_index(choices, index));
}

gboolean
lf_effects_choose(
	LfEffect  *effect,
	gint       index,
	GError   **error
){
	g_autoptr(GPtrArray) choices = NULL;
	LfChoiceEffect *self;

	g_return_val_if_fail(LF_IS_EFFECT(effect), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!LF_IS_CHOICE_EFFECT(effect) || !choice_priv(LF_CHOICE_EFFECT(effect))->pending ||
	    lf_effect_has_ended(effect)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: no choice is pending",
		            lf_effect_get_key(effect));
		return FALSE;
	}
	self = LF_CHOICE_EFFECT(effect);
	if (index < 0) {
		LF_CHOICE_EFFECT_GET_CLASS(self)->cancel(self);
		return TRUE;
	}
	choices = LF_CHOICE_EFFECT_GET_CLASS(self)->get_choices(self);
	if ((guint)index >= choices->len) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: choice %d of %u",
		            lf_effect_get_key(effect), index, choices->len);
		return FALSE;
	}
	return LF_CHOICE_EFFECT_GET_CLASS(self)->choose(self, (guint)index, error);
}

/* ================================================================== */
/* helpers                                                             */

/* a HUD message for the player whoever the host is (soul trap) */
static void
hud(
	LfEffect    *effect,
	const gchar *text
){
	LfEffectManager *manager;
	LfSession *session;

	manager = lf_effect_get_manager(effect);
	session = manager != NULL ? lf_effect_manager_get_session(manager) : NULL;
	if (session != NULL)
		lf_session_post_message(session, text);
	else
		g_debug("magic: %s", text);
}

/* the item carries the classic enchantment (@type, @param) */
static gboolean
item_has_enchantment(
	LfItem *item,
	gint    type,
	gint    param
){
	guint i;

	for (i = 0; i < lf_item_get_enchantment_count(item); i++) {
		gint t;
		gint p;

		if (lf_item_get_enchantment(item, i, &t, &p) && t == type && p == param)
			return TRUE;
	}
	return FALSE;
}

/* the host's entities within PlayerGPS range (snapshot, transfer full) */
static GPtrArray *
nearby_entities(LfEffect *effect)
{
	GPtrArray *found;
	LfEffectManager *manager;
	LfSession *session;
	LfEntityManager *entities;
	LfEntity *host;
	gfloat here[3];
	guint i;

	found = g_ptr_array_new_with_free_func(g_object_unref);
	manager = lf_effect_get_manager(effect);
	host = lf_effect_get_entity(effect);
	session = manager != NULL ? lf_effect_manager_get_session(manager) : NULL;
	entities = session != NULL ? lf_session_get_entities(session) : NULL;
	if (entities == NULL || host == NULL)
		return found;
	lf_entity_get_position(host, here);
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *other;
		gfloat there[3];
		gfloat dx;
		gfloat dy;
		gfloat dz;

		other = lf_entity_manager_get_entity(entities, i);
		if (other == host)
			continue;
		lf_entity_get_position(other, there);
		dx = there[0] - here[0];
		dy = there[1] - here[1];
		dz = there[2] - here[2];
		if (sqrtf(dx * dx + dy * dy + dz * dz) < LF_EFFECTS_B_NEARBY_RANGE)
			g_ptr_array_add(found, g_object_ref(other));
	}
	return found;
}

/* the enemy group of a monster, LF_ENEMY_GROUP_NONE for anything else */
static LfEnemyGroup
entity_group(LfEntity *entity)
{
	if (!LF_IS_ENEMY(entity) || lf_entity_get_kind(entity) != LF_ENTITY_KIND_MONSTER)
		return LF_ENEMY_GROUP_NONE;
	if (lf_enemy_get_definition(LF_ENEMY(entity)) != NULL)
		return lf_formulas_enemy_group(lf_enemy_get_definition(LF_ENEMY(entity)));
	return lf_formulas_monster_enemy_group(lf_enemy_get_mobile_id(LF_ENEMY(entity)));
}

/* ================================================================== */
/* Comprehend Languages (DFU ComprehendLanguages.cs)                   */

/*
 * An incumbent with a custom chance: M6's NPC dialogue rolls it when an
 * enemy would talk.  Until then it only runs (and stacks its rounds).
 */
#define LF_TYPE_COMPREHEND_LANGUAGES_EFFECT (lf_comprehend_languages_effect_get_type())
G_DECLARE_FINAL_TYPE(LfComprehendLanguagesEffect, lf_comprehend_languages_effect, LF,
                     COMPREHEND_LANGUAGES_EFFECT, LfIncumbentEffect)

struct _LfComprehendLanguagesEffect {
	LfIncumbentEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfComprehendLanguagesEffect, lf_comprehend_languages_effect,
                    LF_TYPE_INCUMBENT_EFFECT)

static gboolean
comprehend_is_like_kind(
	LfIncumbentEffect *self,
	LfIncumbentEffect *other
){
	(void)self;
	return LF_IS_COMPREHEND_LANGUAGES_EFFECT(other);
}

static void
lf_comprehend_languages_effect_class_init(LfComprehendLanguagesEffectClass *klass)
{
	LF_INCUMBENT_EFFECT_CLASS(klass)->is_like_kind = comprehend_is_like_kind;
}

static void
lf_comprehend_languages_effect_init(LfComprehendLanguagesEffect *self)
{
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(LF_EFFECT(self));
	lf_effect_properties_set_key(props, "ComprehendLanguages");
	props->classic_key = lf_magic_make_classic_key(44, LF_MAGIC_SUBGROUP_NONE,
	                                               LF_MAGIC_FAMILY_SPELLS);
	lf_effect_properties_set_names(props, "Comprehend Languages", NULL);
	props->spellmaker_text = 1605;
	props->spellbook_text = 1305;
	props->support_duration = TRUE;
	props->support_chance = TRUE;
	props->chance_function = LF_CHANCE_FUNCTION_CUSTOM;
	props->allowed_targets = LF_EFFECT_TARGET_CASTER;
	props->allowed_elements = LF_EFFECT_ELEMENT_MAGIC;
	props->allowed_stations = LF_MAGIC_STATION_SPELLMAKER;
	props->magic_skill = LF_SKILL_MYSTICISM;
	lf_effects_set_costs(&props->duration_costs, 60.0f, 68.0f);
	lf_effects_set_costs(&props->chance_costs, 40.0f, 68.0f);
}

/* ================================================================== */
/* Create Item (DFU CreateItem.cs)                                     */

typedef enum {
	CREATE_ARMOR,
	CREATE_WEAPON,
	CREATE_ROBES
} CreateKind;

/* DFU CreateItemSelection, in order, with its English label */
typedef struct {
	const gchar *label;
	CreateKind   kind;
	gint         template_index;   /* DFU Armor / Weapons value */
	gint         material;
} CreateChoice;

static const CreateChoice create_choices[] = {
	{ "Leather Cuirass", CREATE_ARMOR, 102, ARMOR_LEATHER },
	{ "Leather Gauntlets", CREATE_ARMOR, 103, ARMOR_LEATHER },
	{ "Leather Greaves", CREATE_ARMOR, 104, ARMOR_LEATHER },
	{ "Leather Left Pauldron", CREATE_ARMOR, 105, ARMOR_LEATHER },
	{ "Leather Right Pauldron", CREATE_ARMOR, 106, ARMOR_LEATHER },
	{ "Leather Helm", CREATE_ARMOR, 107, ARMOR_LEATHER },
	{ "Leather Boots", CREATE_ARMOR, 108, ARMOR_LEATHER },
	{ "Chain Cuirass", CREATE_ARMOR, 102, ARMOR_CHAIN },
	{ "Chain Gauntlets", CREATE_ARMOR, 103, ARMOR_CHAIN },
	{ "Chain Greaves", CREATE_ARMOR, 104, ARMOR_CHAIN },
	{ "Chain Left Pauldron", CREATE_ARMOR, 105, ARMOR_CHAIN },
	{ "Chain Right Pauldron", CREATE_ARMOR, 106, ARMOR_CHAIN },
	{ "Chain Helm", CREATE_ARMOR, 107, ARMOR_CHAIN },
	{ "Chain Boots", CREATE_ARMOR, 108, ARMOR_CHAIN },
	{ "Steel Cuirass", CREATE_ARMOR, 102, ARMOR_STEEL },
	{ "Steel Gauntlets", CREATE_ARMOR, 103, ARMOR_STEEL },
	{ "Steel Greaves", CREATE_ARMOR, 104, ARMOR_STEEL },
	{ "Steel Left Pauldron", CREATE_ARMOR, 105, ARMOR_STEEL },
	{ "Steel Right Pauldron", CREATE_ARMOR, 106, ARMOR_STEEL },
	{ "Steel Helm", CREATE_ARMOR, 107, ARMOR_STEEL },
	{ "Steel Boots", CREATE_ARMOR, 108, ARMOR_STEEL },
	{ "Steel Buckler", CREATE_ARMOR, 109, ARMOR_STEEL },
	{ "Steel Dagger", CREATE_WEAPON, 113, WEAPON_STEEL },
	{ "Steel Longsword", CREATE_WEAPON, 120, WEAPON_STEEL },
	{ "Steel Staff", CREATE_WEAPON, 115, WEAPON_STEEL },
	{ "Short Bow", CREATE_WEAPON, 129, WEAPON_STEEL },
	{ "Arrows", CREATE_WEAPON, 131, WEAPON_STEEL },
	{ "Steel Battle Axe", CREATE_WEAPON, 127, WEAPON_STEEL },
	{ "Robes", CREATE_ROBES, 0, -1 }
};

/* DFU MensClothing.Plain_robes / WomensClothing.Plain_robes */
#define TEMPLATE_MENS_ROBES   (163)
#define TEMPLATE_WOMENS_ROBES (200)

#define LF_TYPE_CREATE_ITEM_EFFECT (lf_create_item_effect_get_type())
G_DECLARE_FINAL_TYPE(LfCreateItemEffect, lf_create_item_effect, LF, CREATE_ITEM_EFFECT,
                     LfChoiceEffect)

struct _LfCreateItemEffect {
	LfChoiceEffect parent_instance;

	guint64 item_uid;   /* the conjured item, 0 before the choice */
};

G_DEFINE_FINAL_TYPE(LfCreateItemEffect, lf_create_item_effect, LF_TYPE_CHOICE_EFFECT)

/* DFU PromptPlayer: the player only */
static void
create_item_start(
	LfEffect        *effect,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LF_EFFECT_CLASS(lf_create_item_effect_parent_class)->start(effect, manager, caster);
	if (lf_effects_b_host_is_player(effect))
		lf_choice_effect_set_pending(LF_CHOICE_EFFECT(effect), TRUE);
}

static GPtrArray *
create_item_get_choices(LfChoiceEffect *self)
{
	GPtrArray *labels;
	guint i;

	(void)self;
	labels = g_ptr_array_new_with_free_func(g_free);
	for (i = 0; i < G_N_ELEMENTS(create_choices); i++)
		g_ptr_array_add(labels, g_strdup(create_choices[i].label));
	return labels;
}

/* DFU CreateTempItem for the host's gender and race */
static LfItem *
create_item_build(
	LfEffect            *effect,
	const CreateChoice  *choice,
	GError             **error
){
	LfEffectManager *manager;
	LfSession *session;
	LfItemTemplateTable *templates;
	LfEntity *host;
	LfMobileGender gender;
	LfItemGroup group;
	gint group_index;

	manager = lf_effect_get_manager(effect);
	session = manager != NULL ? lf_effect_manager_get_session(manager) : NULL;
	templates = session != NULL ? lf_session_get_item_templates(session) : NULL;
	host = lf_effect_get_entity(effect);
	if (templates == NULL || host == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "Create Item: no item templates (FALL.EXE) in this session");
		return NULL;
	}
	gender = lf_entity_get_gender(host);
	switch (choice->kind) {
	case CREATE_ARMOR:
		return lf_item_builder_create_armor(templates, choice->template_index, choice->material,
		                                    gender, lf_effect_manager_get_random(manager), error);
	case CREATE_WEAPON:
		return lf_item_builder_create_weapon(templates, choice->template_index, choice->material,
		                                     gender, lf_effect_manager_get_random(manager), error);
	case CREATE_ROBES:
	default:
		group = lf_item_template_table_get_group(
			templates, gender == LF_MOBILE_GENDER_FEMALE ? TEMPLATE_WOMENS_ROBES :
			TEMPLATE_MENS_ROBES, &group_index);
		if (group == LF_ITEM_GROUP_NONE) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "Create Item: no robes template");
			return NULL;
		}
		return lf_item_new_with_gender(templates, group, group_index, -1,
		                               gender == LF_MOBILE_GENDER_FEMALE, error);
	}
}

static gboolean
create_item_choose(
	LfChoiceEffect  *self,
	guint            index,
	GError         **error
){
	g_autoptr(LfItem) item = NULL;
	LfCreateItemEffect *create;
	LfEntity *host;

	create = LF_CREATE_ITEM_EFFECT(self);
	host = lf_effect_get_entity(LF_EFFECT(self));
	if (host == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "Create Item: the host is gone");
		return FALSE;
	}
	item = create_item_build(LF_EFFECT(self), &create_choices[index], error);
	if (item == NULL)
		return FALSE;
	lf_item_collection_add(lf_entity_get_items(host), item);
	create->item_uid = lf_item_get_uid(item);
	/* the prompt closes; the item lasts for the rest of the duration */
	lf_choice_effect_set_pending(self, FALSE);
	return TRUE;
}

/* the conjured item vanishes with the effect (DFU TimeForItemToDisappear) */
static void
create_item_end(LfEffect *effect)
{
	LfCreateItemEffect *self;
	LfEntity *host;
	LfItem *item;

	self = LF_CREATE_ITEM_EFFECT(effect);
	LF_EFFECT_CLASS(lf_create_item_effect_parent_class)->end(effect);
	host = lf_effect_get_entity(effect);
	if (self->item_uid == 0 || host == NULL)
		return;
	item = lf_item_collection_find(lf_entity_get_items(host), self->item_uid);
	if (item != NULL) {
		g_autoptr(LfItem) held = NULL;

		held = (LfItem *)g_object_ref(item);
		if (lf_equip_table_get_slot(lf_entity_get_equipment(host), held) != LF_EQUIP_SLOT_NONE)
			lf_equip_table_force_unequip(lf_entity_get_equipment(host), held);
		lf_item_collection_remove(lf_entity_get_items(host), held);
	}
	self->item_uid = 0;
}

/* DFU AllowCancel = false; closing the prompt ends the effect */
static void
create_item_cancel(LfChoiceEffect *self)
{
	LF_CHOICE_EFFECT_CLASS(lf_create_item_effect_parent_class)->cancel(self);
	lf_effect_set_rounds_remaining(LF_EFFECT(self), 0);
}

static GVariant *
create_item_save_data(LfEffect *effect)
{
	return g_variant_new_uint64(LF_CREATE_ITEM_EFFECT(effect)->item_uid);
}

static gboolean
create_item_restore_data(
	LfEffect  *effect,
	GVariant  *data,
	GError   **error
){
	if (data == NULL)
		return TRUE;
	if (!g_variant_is_of_type(data, G_VARIANT_TYPE_UINT64)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "Create Item: save data of type %s, expected t",
		            g_variant_get_type_string(data));
		return FALSE;
	}
	LF_CREATE_ITEM_EFFECT(effect)->item_uid = g_variant_get_uint64(data);
	return TRUE;
}

static void
lf_create_item_effect_class_init(LfCreateItemEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->start = create_item_start;
	LF_EFFECT_CLASS(klass)->end = create_item_end;
	LF_EFFECT_CLASS(klass)->save_data = create_item_save_data;
	LF_EFFECT_CLASS(klass)->restore_data = create_item_restore_data;
	LF_CHOICE_EFFECT_CLASS(klass)->get_choices = create_item_get_choices;
	LF_CHOICE_EFFECT_CLASS(klass)->choose = create_item_choose;
	LF_CHOICE_EFFECT_CLASS(klass)->cancel = create_item_cancel;
}

static void
lf_create_item_effect_init(LfCreateItemEffect *self)
{
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(LF_EFFECT(self));
	lf_effect_properties_set_key(props, "CreateItem");
	props->classic_key = lf_magic_make_classic_key(2, LF_MAGIC_SUBGROUP_NONE,
	                                               LF_MAGIC_FAMILY_SPELLS);
	lf_effect_properties_set_names(props, "Create Item", NULL);
	props->spellmaker_text = 1507;
	props->spellbook_text = 1207;
	props->support_duration = TRUE;
	props->show_spell_icon = FALSE;
	props->allowed_targets = LF_EFFECT_TARGET_CASTER;
	props->allowed_elements = LF_EFFECT_ELEMENT_MAGIC;
	props->allowed_stations = LF_MAGIC_STATION_SPELLMAKER;
	props->magic_skill = LF_SKILL_MYSTICISM;
	lf_effects_set_costs(&props->duration_costs, 60.0f, 120.0f);
}

/* ================================================================== */
/* Dispel Daedra / Dispel Undead (DFU DispelDaedra.cs, DispelUndead.cs) */

/*
 * Start: every enemy of the group within range is dispelled on a roll
 * of the effect's chance.  Like classic the enemy is not killed: it is
 * removed from the world and leaves no corpse or loot (this can break
 * quests, as in classic).
 */
static void
dispel_group(
	LfEffect     *effect,
	LfEnemyGroup  group
){
	g_autoptr(GPtrArray) near = NULL;
	LfEffectManager *manager;
	LfSession *session;
	guint i;

	manager = lf_effect_get_manager(effect);
	session = manager != NULL ? lf_effect_manager_get_session(manager) : NULL;
	if (session == NULL || lf_session_get_entities(session) == NULL)
		return;
	near = nearby_entities(effect);
	for (i = 0; i < near->len; i++) {
		LfEntity *other;

		other = LF_ENTITY(g_ptr_array_index(near, i));
		if (lf_entity_is_dead(other) || entity_group(other) != group)
			continue;
		if (lf_effect_roll_chance(effect))
			lf_entity_manager_remove(lf_session_get_entities(session), other);
	}
}

#define LF_TYPE_DISPEL_DAEDRA_EFFECT (lf_dispel_daedra_effect_get_type())
G_DECLARE_FINAL_TYPE(LfDispelDaedraEffect, lf_dispel_daedra_effect, LF, DISPEL_DAEDRA_EFFECT,
                     LfEffect)

struct _LfDispelDaedraEffect {
	LfEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfDispelDaedraEffect, lf_dispel_daedra_effect, LF_TYPE_EFFECT)

static void
dispel_daedra_start(
	LfEffect        *effect,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LF_EFFECT_CLASS(lf_dispel_daedra_effect_parent_class)->start(effect, manager, caster);
	dispel_group(effect, LF_ENEMY_GROUP_DAEDRA);
}

static void
lf_dispel_daedra_effect_class_init(LfDispelDaedraEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->start = dispel_daedra_start;
}

/* the SetProperties of the three dispels */
static void
dispel_props(
	LfEffect    *effect,
	const gchar *key,
	guint        subgroup,
	const gchar *subgroup_name,
	gint         text,
	gfloat       cost_a,
	gfloat       cost_b
){
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(effect);
	lf_effect_properties_set_key(props, key);
	props->classic_key = lf_magic_make_classic_key(6, subgroup, LF_MAGIC_FAMILY_SPELLS);
	lf_effect_properties_set_names(props, "Dispel", subgroup_name);
	props->spellmaker_text = text;
	props->spellbook_text = text - 300;
	props->support_chance = TRUE;
	props->chance_function = LF_CHANCE_FUNCTION_CUSTOM;
	props->allowed_targets = LF_EFFECT_TARGET_CASTER;
	props->allowed_elements = LF_EFFECT_ELEMENT_MAGIC;
	props->allowed_stations = LF_MAGIC_STATION_SPELLMAKER;
	props->magic_skill = LF_SKILL_MYSTICISM;
	lf_effects_set_costs(&props->chance_costs, cost_a, cost_b);
}

static void
lf_dispel_daedra_effect_init(LfDispelDaedraEffect *self)
{
	dispel_props(LF_EFFECT(self), "Dispel-Daedra", 2, "Daedra", 1518, 120.0f, 180.0f);
}

#define LF_TYPE_DISPEL_UNDEAD_EFFECT (lf_dispel_undead_effect_get_type())
G_DECLARE_FINAL_TYPE(LfDispelUndeadEffect, lf_dispel_undead_effect, LF, DISPEL_UNDEAD_EFFECT,
                     LfEffect)

struct _LfDispelUndeadEffect {
	LfEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfDispelUndeadEffect, lf_dispel_undead_effect, LF_TYPE_EFFECT)

static void
dispel_undead_start(
	LfEffect        *effect,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LF_EFFECT_CLASS(lf_dispel_undead_effect_parent_class)->start(effect, manager, caster);
	dispel_group(effect, LF_ENEMY_GROUP_UNDEAD);
}

static void
lf_dispel_undead_effect_class_init(LfDispelUndeadEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->start = dispel_undead_start;
}

static void
lf_dispel_undead_effect_init(LfDispelUndeadEffect *self)
{
	dispel_props(LF_EFFECT(self), "Dispel-Undead", 1, "Undead", 1517, 80.0f, 140.0f);
}

/* ================================================================== */
/* Dispel Magic (DFU DispelMagic.cs)                                   */

#define LF_TYPE_DISPEL_MAGIC_EFFECT (lf_dispel_magic_effect_get_type())
G_DECLARE_FINAL_TYPE(LfDispelMagicEffect, lf_dispel_magic_effect, LF, DISPEL_MAGIC_EFFECT,
                     LfChoiceEffect)

struct _LfDispelMagicEffect {
	LfChoiceEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfDispelMagicEffect, lf_dispel_magic_effect, LF_TYPE_CHOICE_EFFECT)

/* DFU ShowIcon: an effect that shows an icon (with rounds or held) */
static gboolean
bundle_shows_icon(LfLiveBundle *bundle)
{
	guint e;

	for (e = 0; e < lf_live_bundle_get_effect_count(bundle); e++) {
		LfEffect *effect;

		effect = lf_live_bundle_get_effect(bundle, e);
		if (lf_effect_get_properties(effect)->show_spell_icon &&
		    (lf_effect_get_rounds_remaining(effect) >= 0 ||
		     lf_live_bundle_get_from_equipped_item(bundle) != NULL))
			return TRUE;
	}
	return FALSE;
}

/* DFU PopulateSpellPicker: spells and held magic items with an icon */
static GPtrArray *
dispel_valid_bundles(LfEffect *effect)
{
	GPtrArray *bundles;
	LfEffectManager *manager;
	guint b;

	bundles = g_ptr_array_new_with_free_func(g_object_unref);
	manager = lf_effect_get_manager(effect);
	if (manager == NULL)
		return bundles;
	for (b = 0; b < lf_effect_manager_get_bundle_count(manager); b++) {
		LfLiveBundle *bundle;
		LfBundleType type;

		bundle = lf_effect_manager_get_bundle(manager, b);
		type = lf_live_bundle_get_bundle_type(bundle);
		if ((type == LF_BUNDLE_TYPE_SPELL || type == LF_BUNDLE_TYPE_HELD_MAGIC_ITEM) &&
		    bundle_shows_icon(bundle))
			g_ptr_array_add(bundles, g_object_ref(bundle));
	}
	return bundles;
}

/*
 * DFU MagicRound: the spell picker opens for a player host (the spell
 * point cost stays spent even when the player cancels, as classic).
 */
static void
dispel_magic_magic_round(LfEffect *effect)
{
	LF_EFFECT_CLASS(lf_dispel_magic_effect_parent_class)->magic_round(effect);
	if (lf_effects_b_host_is_player(effect) &&
	    !lf_choice_effect_is_pending(LF_CHOICE_EFFECT(effect)) &&
	    lf_effect_get_rounds_remaining(effect) == 0)
		lf_choice_effect_set_pending(LF_CHOICE_EFFECT(effect), TRUE);
}

static GPtrArray *
dispel_magic_get_choices(LfChoiceEffect *self)
{
	g_autoptr(GPtrArray) bundles = NULL;
	GPtrArray *labels;
	guint i;

	bundles = dispel_valid_bundles(LF_EFFECT(self));
	labels = g_ptr_array_new_with_free_func(g_free);
	for (i = 0; i < bundles->len; i++) {
		const gchar *name;

		name = lf_live_bundle_get_name(LF_LIVE_BUNDLE(g_ptr_array_index(bundles, i)));
		g_ptr_array_add(labels, g_strdup(name != NULL ? name : ""));
	}
	return labels;
}

/* DFU SpellPicker_OnItemPicked: the player's own spells always go */
static gboolean
dispel_magic_choose(
	LfChoiceEffect  *self,
	guint            index,
	GError         **error
){
	g_autoptr(GPtrArray) bundles = NULL;
	LfLiveBundle *bundle;
	LfEntity *caster;
	gboolean own;

	(void)error;
	bundles = dispel_valid_bundles(LF_EFFECT(self));
	bundle = LF_LIVE_BUNDLE(g_ptr_array_index(bundles, index));
	caster = lf_live_bundle_get_caster(bundle);
	own = caster != NULL ? LF_IS_PLAYER(caster) :
	      lf_live_bundle_get_caster_kind_private(bundle) == (gint)LF_ENTITY_KIND_PLAYER;
	if (own || lf_effect_roll_chance(LF_EFFECT(self))) {
		lf_effect_manager_remove_bundle(lf_effect_get_manager(LF_EFFECT(self)), bundle);
		lf_effects_b_message(LF_EFFECT(self), LF_EFFECTS_B_MSG_DISPEL_SUCCESS);
	} else {
		lf_effects_b_message(LF_EFFECT(self), LF_EFFECTS_B_MSG_DISPEL_FAILED);
	}
	lf_choice_effect_set_pending(self, FALSE);
	lf_effect_set_rounds_remaining(LF_EFFECT(self), 0);
	return TRUE;
}

static void
lf_dispel_magic_effect_class_init(LfDispelMagicEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->magic_round = dispel_magic_magic_round;
	LF_CHOICE_EFFECT_CLASS(klass)->get_choices = dispel_magic_get_choices;
	LF_CHOICE_EFFECT_CLASS(klass)->choose = dispel_magic_choose;
}

static void
lf_dispel_magic_effect_init(LfDispelMagicEffect *self)
{
	dispel_props(LF_EFFECT(self), "Dispel-Magic", 0, "Magic", 1516, 120.0f, 180.0f);
	lf_effect_get_properties_mut(LF_EFFECT(self))->show_spell_icon = FALSE;
}

/* ================================================================== */
/* Lock and Open (DFU Lock.cs, Open.cs)                                */

/*
 * Both wait for the next door the player activates: the effect keeps
 * one forced round (DFU forcedRoundsRemaining) until the door is used or
 * the effect is cancelled.  The action system asks
 * lf_effects_b_door_spell() before it toggles a door the player uses.
 */

#define LF_TYPE_DOOR_SPELL_EFFECT (lf_door_spell_effect_get_type())
G_GNUC_INTERNAL GType lf_door_spell_effect_get_type(void) G_GNUC_CONST;
G_DECLARE_DERIVABLE_TYPE(LfDoorSpellEffect, lf_door_spell_effect, LF, DOOR_SPELL_EFFECT,
                         LfIncumbentEffect)

struct _LfDoorSpellEffectClass {
	LfIncumbentEffectClass parent_class;

	/* DFU StartWaitingForDoor */
	void (*start_waiting) (LfDoorSpellEffect *self);
	/* DFU Trigger*Effect */
	void (*trigger)       (LfDoorSpellEffect *self,
	                       LfActionSystem    *actions,
	                       LfSceneObject     *door);
};

typedef struct {
	gint     forced_rounds;  /* DFU forcedRoundsRemaining */
	gboolean alerted;        /* DFU awakeAlert */
} LfDoorSpellEffectPrivate;

G_DEFINE_ABSTRACT_TYPE_WITH_PRIVATE(LfDoorSpellEffect, lf_door_spell_effect,
                                    LF_TYPE_INCUMBENT_EFFECT)

static LfDoorSpellEffectPrivate *
door_priv(LfDoorSpellEffect *self)
{
	return (LfDoorSpellEffectPrivate *)lf_door_spell_effect_get_instance_private(self);
}

/* DFU CancelEffect */
static void
door_spell_cancel(LfDoorSpellEffect *self)
{
	door_priv(self)->forced_rounds = 0;
	lf_effect_set_rounds_remaining(LF_EFFECT(self), 0);
	lf_incumbent_effect_resign(LF_INCUMBENT_EFFECT(self));
}

static void
door_spell_start(
	LfEffect        *effect,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LfDoorSpellEffect *self;

	self = LF_DOOR_SPELL_EFFECT(effect);
	LF_EFFECT_CLASS(lf_door_spell_effect_parent_class)->start(effect, manager, caster);
	/* a second cast while one waits adds nothing (DFU AddState is empty) */
	if (!lf_incumbent_effect_is_incumbent(LF_INCUMBENT_EFFECT(effect)))
		return;
	door_priv(self)->forced_rounds = 1;
	lf_effect_set_rounds_remaining(effect, 1);
	lf_effects_b_bind_world(effect);
	LF_DOOR_SPELL_EFFECT_GET_CLASS(self)->start_waiting(self);
}

static void
door_spell_resume(
	LfEffect        *effect,
	GVariant        *state,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LfDoorSpellEffect *self;

	self = LF_DOOR_SPELL_EFFECT(effect);
	LF_EFFECT_CLASS(lf_door_spell_effect_parent_class)->resume(effect, state, manager, caster);
	door_priv(self)->forced_rounds = lf_effect_get_rounds_remaining(effect) > 0 ? 1 : 0;
	if (door_priv(self)->forced_rounds == 0)
		return;
	lf_effects_b_bind_world(effect);
	LF_DOOR_SPELL_EFFECT_GET_CLASS(self)->start_waiting(self);
}

/* DFU RemoveRound => forcedRoundsRemaining: no round passes */
static gint
door_spell_remove_round(LfEffect *effect)
{
	return door_priv(LF_DOOR_SPELL_EFFECT(effect))->forced_rounds;
}

static void
door_spell_constant(LfEffect *effect)
{
	LF_EFFECT_CLASS(lf_door_spell_effect_parent_class)->constant_effect(effect);
	if (door_priv(LF_DOOR_SPELL_EFFECT(effect))->forced_rounds > 0)
		lf_effects_b_bind_world(effect);
}

/* DFU AddState: nothing */
static void
door_spell_add_state(
	LfIncumbentEffect *self,
	LfIncumbentEffect *incumbent
){
	(void)self;
	(void)incumbent;
}

static gboolean
door_spell_is_like_kind(
	LfIncumbentEffect *self,
	LfIncumbentEffect *other
){
	return G_TYPE_FROM_INSTANCE(self) == G_TYPE_FROM_INSTANCE(other);
}

static void
lf_door_spell_effect_class_init(LfDoorSpellEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->start = door_spell_start;
	LF_EFFECT_CLASS(klass)->resume = door_spell_resume;
	LF_EFFECT_CLASS(klass)->remove_round = door_spell_remove_round;
	LF_EFFECT_CLASS(klass)->constant_effect = door_spell_constant;
	LF_INCUMBENT_EFFECT_CLASS(klass)->add_state = door_spell_add_state;
	LF_INCUMBENT_EFFECT_CLASS(klass)->is_like_kind = door_spell_is_like_kind;
}

static void
lf_door_spell_effect_init(LfDoorSpellEffect *self)
{
	door_priv(self)->forced_rounds = 1;
}

/* the player's door use; NULL host level 1 */
static gint
host_level(LfEffect *effect)
{
	LfEntity *host;

	host = lf_effect_get_entity(effect);
	return host != NULL ? lf_entity_get_level(host) : 1;
}

/* --- Lock --- */

#define LF_TYPE_LOCK_EFFECT (lf_lock_effect_get_type())
G_DECLARE_FINAL_TYPE(LfLockEffect, lf_lock_effect, LF, LOCK_EFFECT, LfDoorSpellEffect)

struct _LfLockEffect {
	LfDoorSpellEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfLockEffect, lf_lock_effect, LF_TYPE_DOOR_SPELL_EFFECT)

static void
lock_start_waiting(LfDoorSpellEffect *self)
{
	if (!lf_effect_get_chance_success(LF_EFFECT(self))) {
		door_spell_cancel(self);
		return;
	}
	if (!door_priv(self)->alerted && lf_effects_b_host_is_player(LF_EFFECT(self))) {
		lf_effects_b_message(LF_EFFECT(self), LF_EFFECTS_B_MSG_READY_TO_LOCK);
		door_priv(self)->alerted = TRUE;
	}
}

/* DFU TriggerLockEffect: lock to the caster's level, close an open door */
static void
lock_trigger(
	LfDoorSpellEffect *self,
	LfActionSystem    *actions,
	LfSceneObject     *door
){
	if (door_priv(self)->forced_rounds == 0)
		return;
	if (lf_action_system_get_door_lock(actions, door) > 0) {
		lf_effects_b_message(LF_EFFECT(self), LF_EFFECTS_B_MSG_ALREADY_LOCKED);
	} else {
		lf_action_system_set_door_lock(actions, door, host_level(LF_EFFECT(self)));
		lf_effects_b_message(LF_EFFECT(self), LF_EFFECTS_B_MSG_DOOR_LOCKED);
	}
	if (lf_action_system_is_open(actions, door)) {
		/* closing does not check the lock */
		lf_action_system_toggle_door(actions, door, NULL);
	}
	door_spell_cancel(self);
}

static void
lf_lock_effect_class_init(LfLockEffectClass *klass)
{
	LF_DOOR_SPELL_EFFECT_CLASS(klass)->start_waiting = lock_start_waiting;
	LF_DOOR_SPELL_EFFECT_CLASS(klass)->trigger = lock_trigger;
}

static void
lf_lock_effect_init(LfLockEffect *self)
{
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(LF_EFFECT(self));
	lf_effect_properties_set_key(props, LF_EFFECTS_B_KEY_LOCK);
	props->classic_key = lf_magic_make_classic_key(16, LF_MAGIC_SUBGROUP_NONE,
	                                               LF_MAGIC_FAMILY_SPELLS);
	lf_effect_properties_set_names(props, "Lock", NULL);
	props->spellmaker_text = 1564;
	props->spellbook_text = 1264;
	props->show_spell_icon = FALSE;
	props->support_chance = TRUE;
	props->allowed_targets = LF_EFFECT_TARGET_CASTER;
	props->allowed_elements = LF_EFFECT_ELEMENT_MAGIC;
	props->allowed_stations = LF_MAGIC_STATION_SPELLMAKER;
	props->magic_skill = LF_SKILL_MYSTICISM;
	/* MakeEffectCosts(28, 120, 120): 120 gold offset */
	lf_effect_costs_make(&props->chance_costs, 28.0f, 120.0f, 120.0f);
}

/* --- Open --- */

#define LF_TYPE_OPEN_EFFECT (lf_open_effect_get_type())
G_DECLARE_FINAL_TYPE(LfOpenEffect, lf_open_effect, LF, OPEN_EFFECT, LfDoorSpellEffect)

struct _LfOpenEffect {
	LfDoorSpellEffect parent_instance;

	gboolean cast_by_item;
	gboolean cast_by_skeleton_key;
};

G_DEFINE_FINAL_TYPE(LfOpenEffect, lf_open_effect, LF_TYPE_DOOR_SPELL_EFFECT)

/* DFU CheckCastByItem: Skeleton's Key opens even magical locks */
static void
open_check_cast_by_item(LfOpenEffect *self)
{
	LfLiveBundle *bundle;
	LfItem *item;

	bundle = lf_effect_get_bundle(LF_EFFECT(self));
	item = bundle != NULL ? lf_live_bundle_get_cast_by_item(bundle) : NULL;
	self->cast_by_item = item != NULL;
	self->cast_by_skeleton_key = item != NULL && lf_item_is_artifact(item) &&
	                             item_has_enchantment(item,
	                                                  LF_ENCHANTMENT_TYPE_SPECIAL_ARTIFACT_EFFECT,
	                                                  ARTIFACT_SKELETONS_KEY);
}

static void
open_start_waiting(LfDoorSpellEffect *self)
{
	LfOpenEffect *open;

	open = LF_OPEN_EFFECT(self);
	open_check_cast_by_item(open);
	/* items always pass the chance, never the lock level */
	if (!open->cast_by_item && !open->cast_by_skeleton_key &&
	    !lf_effect_roll_chance(LF_EFFECT(self))) {
		lf_effects_b_message(LF_EFFECT(self), LF_MAGIC_MSG_EFFECT_FAILED);
		door_spell_cancel(self);
		return;
	}
	if (!door_priv(self)->alerted && lf_effects_b_host_is_player(LF_EFFECT(self))) {
		lf_effects_b_message(LF_EFFECT(self), LF_EFFECTS_B_MSG_READY_TO_OPEN);
		door_priv(self)->alerted = TRUE;
	}
}

/* DFU TriggerOpenEffect: unlock up to the caster's level, open */
static void
open_trigger(
	LfDoorSpellEffect *self,
	LfActionSystem    *actions,
	LfSceneObject     *door
){
	gint lock;

	if (door_priv(self)->forced_rounds == 0)
		return;
	lock = lf_action_system_get_door_lock(actions, door);
	if (lock > 0) {
		if (LF_OPEN_EFFECT(self)->cast_by_skeleton_key || lock <= host_level(LF_EFFECT(self))) {
			lf_action_system_set_door_lock(actions, door, 0);
			lock = 0;
		} else {
			lf_effects_b_message(LF_EFFECT(self), LF_EFFECTS_B_MSG_OPEN_FAILED);
		}
	}
	if (lock == 0 && !lf_action_system_is_open(actions, door))
		lf_action_system_toggle_door(actions, door, NULL);
	door_spell_cancel(self);
}

static void
lf_open_effect_class_init(LfOpenEffectClass *klass)
{
	LF_DOOR_SPELL_EFFECT_CLASS(klass)->start_waiting = open_start_waiting;
	LF_DOOR_SPELL_EFFECT_CLASS(klass)->trigger = open_trigger;
}

static void
lf_open_effect_init(LfOpenEffect *self)
{
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(LF_EFFECT(self));
	lf_effect_properties_set_key(props, LF_EFFECTS_B_KEY_OPEN);
	props->classic_key = lf_magic_make_classic_key(17, LF_MAGIC_SUBGROUP_NONE,
	                                               LF_MAGIC_FAMILY_SPELLS);
	lf_effect_properties_set_names(props, "Open", NULL);
	props->spellmaker_text = 1565;
	props->spellbook_text = 1265;
	props->show_spell_icon = FALSE;
	props->support_chance = TRUE;
	props->chance_function = LF_CHANCE_FUNCTION_CUSTOM;
	props->allowed_targets = LF_EFFECT_TARGET_CASTER;
	props->allowed_elements = LF_EFFECT_ELEMENT_MAGIC;
	props->allowed_stations = LF_MAGIC_STATION_SPELLMAKER;
	props->magic_skill = LF_SKILL_MYSTICISM;
	lf_effects_set_costs(&props->chance_costs, 20.0f, 100.0f);
}

/* DFU PlayerActivate.HandleLockEffect, then HandleOpenEffect */
gboolean
lf_effects_b_door_spell(
	LfEffectManager *manager,
	LfActionSystem  *actions,
	LfSceneObject   *door
){
	LfEffect *effect;

	if (manager == NULL || actions == NULL || door == NULL)
		return FALSE;
	effect = lf_effect_manager_find_incumbent(manager, LF_EFFECTS_B_KEY_LOCK);
	if (effect == NULL || !LF_IS_LOCK_EFFECT(effect))
		effect = lf_effect_manager_find_incumbent(manager, LF_EFFECTS_B_KEY_OPEN);
	if (effect == NULL || !LF_IS_DOOR_SPELL_EFFECT(effect) ||
	    door_priv(LF_DOOR_SPELL_EFFECT(effect))->forced_rounds == 0)
		return FALSE;
	LF_DOOR_SPELL_EFFECT_GET_CLASS(effect)->trigger(LF_DOOR_SPELL_EFFECT(effect), actions, door);
	return TRUE;
}

/* ================================================================== */
/* Silence (DFU Silence.cs)                                            */

#define LF_TYPE_SILENCE_EFFECT (lf_silence_effect_get_type())
G_DECLARE_FINAL_TYPE(LfSilenceEffect, lf_silence_effect, LF, SILENCE_EFFECT, LfFlagEffect)

struct _LfSilenceEffect {
	LfFlagEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfSilenceEffect, lf_silence_effect, LF_TYPE_FLAG_EFFECT)

static void
lf_silence_effect_class_init(LfSilenceEffectClass *klass)
{
	LF_FLAG_EFFECT_CLASS(klass)->flag = LF_ENTITY_EFFECT_FLAGS_SILENCED;
	LF_FLAG_EFFECT_CLASS(klass)->message = LF_MAGIC_MSG_SILENCED;
	LF_FLAG_EFFECT_CLASS(klass)->aggro = TRUE;
}

static void
lf_silence_effect_init(LfSilenceEffect *self)
{
	LfEffectProperties *props;

	props = lf_effects_b_flag_props(LF_EFFECT(self), "Silence", 19, LF_MAGIC_SUBGROUP_NONE,
	                                "Silence", 1567);
	props->support_chance = TRUE;
	props->allowed_targets = LF_EFFECT_TARGETS_ALL;
	props->allowed_elements = LF_EFFECT_ELEMENTS_ALL;
	props->allowed_stations = LF_MAGIC_STATION_SPELLMAKER;
	props->magic_skill = LF_SKILL_MYSTICISM;
	lf_effects_set_costs(&props->duration_costs, 20.0f, 100.0f);
	lf_effects_set_costs(&props->chance_costs, 20.0f, 100.0f);
}

/* ================================================================== */
/* Soul Trap (DFU SoulTrap.cs)                                         */

#define LF_TYPE_SOUL_TRAP_EFFECT (lf_soul_trap_effect_get_type())
G_DECLARE_FINAL_TYPE(LfSoulTrapEffect, lf_soul_trap_effect, LF, SOUL_TRAP_EFFECT,
                     LfIncumbentEffect)

struct _LfSoulTrapEffect {
	LfIncumbentEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfSoulTrapEffect, lf_soul_trap_effect, LF_TYPE_INCUMBENT_EFFECT)

/*
 * DFU ChanceSuccess => true: the effect always lands; the chance is
 * rolled when the host dies (RollTrapChance).
 */
static gboolean
soul_trap_roll_chance(LfEffect *effect)
{
	(void)effect;
	return TRUE;
}

/* DFU RollTrapChance: the base chance roll */
static gboolean
soul_trap_roll_trap(LfEffect *effect)
{
	LfEffectManager *manager;
	LfRandom *random;

	manager = lf_effect_get_manager(effect);
	random = manager != NULL ? lf_effect_manager_get_random(manager) :
	         lf_effect_get_random_private(effect);
	return lf_random_success_roll(random, lf_effect_get_chance_value(effect));
}

/* DFU BecomeIncumbent: monsters only */
static void
soul_trap_become_incumbent(LfIncumbentEffect *self)
{
	LfEntity *host;

	LF_INCUMBENT_EFFECT_CLASS(lf_soul_trap_effect_parent_class)->become_incumbent(self);
	host = lf_effect_get_entity(LF_EFFECT(self));
	if (host == NULL)
		return;
	switch (lf_entity_get_kind(host)) {
	case LF_ENTITY_KIND_MONSTER:
		hud(LF_EFFECT(self), LF_EFFECTS_B_MSG_TRAP_ACTIVE);
		lf_effects_b_ensure_damage_hook(LF_EFFECT(self));
		break;
	case LF_ENTITY_KIND_CLASS:
	case LF_ENTITY_KIND_NPC:
		hud(LF_EFFECT(self), LF_EFFECTS_B_MSG_TRAP_HUMANOID);
		lf_incumbent_effect_resign(self);
		lf_effect_end(LF_EFFECT(self));
		break;
	case LF_ENTITY_KIND_PLAYER:
	default:
		lf_incumbent_effect_resign(self);
		lf_effect_end(LF_EFFECT(self));
		break;
	}
}

static void
soul_trap_resume(
	LfEffect        *effect,
	GVariant        *state,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LF_EFFECT_CLASS(lf_soul_trap_effect_parent_class)->resume(effect, state, manager, caster);
	lf_effects_b_ensure_damage_hook(effect);
}

static gboolean
soul_trap_is_like_kind(
	LfIncumbentEffect *self,
	LfIncumbentEffect *other
){
	(void)self;
	return LF_IS_SOUL_TRAP_EFFECT(other);
}

static void
lf_soul_trap_effect_class_init(LfSoulTrapEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->roll_chance = soul_trap_roll_chance;
	LF_EFFECT_CLASS(klass)->resume = soul_trap_resume;
	LF_INCUMBENT_EFFECT_CLASS(klass)->become_incumbent = soul_trap_become_incumbent;
	LF_INCUMBENT_EFFECT_CLASS(klass)->is_like_kind = soul_trap_is_like_kind;
}

static void
lf_soul_trap_effect_init(LfSoulTrapEffect *self)
{
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(LF_EFFECT(self));
	lf_effect_properties_set_key(props, LF_EFFECTS_B_KEY_SOUL_TRAP);
	props->classic_key = lf_magic_make_classic_key(12, LF_MAGIC_SUBGROUP_NONE,
	                                               LF_MAGIC_FAMILY_SPELLS);
	lf_effect_properties_set_names(props, "Soul Trap", NULL);
	props->spellmaker_text = 1603;
	props->spellbook_text = 1303;
	props->show_spell_icon = FALSE;
	props->support_duration = TRUE;
	props->support_chance = TRUE;
	props->allowed_targets = LF_EFFECT_TARGETS_OTHER;
	props->allowed_elements = LF_EFFECT_ELEMENTS_ALL;
	props->allowed_stations = LF_MAGIC_STATION_SPELLMAKER;
	props->magic_skill = LF_SKILL_MYSTICISM;
	lf_effects_set_costs(&props->duration_costs, 60.0f, 68.0f);
	lf_effects_set_costs(&props->chance_costs, 40.0f, 68.0f);
}

/* DFU SoulTrap.FillEmptyTrapItem */
gboolean
lf_effects_fill_soul_trap(
	LfEntity *owner,
	gint      mobile_id,
	gboolean  azuras_star_only
){
	LfItemCollection *items;
	LfItem *empty;
	guint i;

	g_return_val_if_fail(LF_IS_ENTITY(owner), FALSE);

	items = lf_entity_get_items(owner);
	empty = NULL;

	/* an empty Azura's Star first */
	for (i = 0; i < lf_item_collection_get_count(items) && empty == NULL; i++) {
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		if (lf_item_get_template_index(item) == TEMPLATE_AMULET &&
		    item_has_enchantment(item, LF_ENCHANTMENT_TYPE_SPECIAL_ARTIFACT_EFFECT,
		                         ARTIFACT_AZURAS_STAR) &&
		    lf_item_get_trapped_soul(item) < 0)
			empty = item;
	}
	if (empty == NULL && azuras_star_only)
		return FALSE;

	/* then the first empty soul gem */
	for (i = 0; i < lf_item_collection_get_count(items) && empty == NULL; i++) {
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		if (lf_item_get_template_index(item) == TEMPLATE_SOUL_TRAP &&
		    lf_item_get_trapped_soul(item) < 0)
			empty = item;
	}
	if (empty == NULL)
		return FALSE;
	lf_item_set_trapped_soul(empty, mobile_id);
	return TRUE;
}

/*
 * DFU EnemyEntity.AttemptSoulTrap: a killing hit on a monster with a
 * running Soul Trap rolls its chance; a success puts the soul into the
 * caster's first empty gem (the enemy dies), or, with no gem free,
 * keeps the enemy at 1 health; a failure lets it die.  A monster that
 * dies anyway goes into the player's equipped, empty Azura's Star (DFU
 * DaggerfallEntityBehaviour's IsAzurasStarEquipped check).
 */
gint
lf_effects_b_soul_trap_on_death(
	LfEntity *target,
	gint      amount
){
	LfEffect *effect;
	LfEntity *owner;
	LfEffectManager *manager;
	LfSession *session;

	if (!LF_IS_ENEMY(target) || lf_entity_get_kind(target) != LF_ENTITY_KIND_MONSTER)
		return amount;
	manager = lf_entity_get_effects(target);
	session = lf_effect_manager_get_session(manager);
	effect = lf_effect_manager_find_incumbent(manager, LF_EFFECTS_B_KEY_SOUL_TRAP);
	if (effect != NULL && LF_IS_SOUL_TRAP_EFFECT(effect) && !lf_effect_has_ended(effect)) {
		/* the gems are the player's (DFU: always the player's inventory) */
		owner = session != NULL && lf_session_get_player(session) != NULL ?
		        LF_ENTITY(lf_session_get_player(session)) : lf_effect_get_caster(effect);
		if (!soul_trap_roll_trap(effect)) {
			hud(effect, LF_EFFECTS_B_MSG_TRAP_FAIL);
		} else if (owner != NULL &&
		           lf_effects_fill_soul_trap(owner, lf_enemy_get_mobile_id(LF_ENEMY(target)),
		                                     FALSE)) {
			hud(effect, LF_EFFECTS_B_MSG_TRAP_SUCCESS);
			lf_incumbent_effect_resign(LF_INCUMBENT_EFFECT(effect));
			return amount;
		} else {
			hud(effect, LF_EFFECTS_B_MSG_TRAP_NONE_EMPTY);
			return MAX(lf_entity_get_health(target) - 1, 0);
		}
	}

	/* the monster dies: an equipped, empty Azura's Star always takes it */
	owner = session != NULL && lf_session_get_player(session) != NULL ?
	        LF_ENTITY(lf_session_get_player(session)) : NULL;
	if (owner != NULL && lf_effects_c_azuras_star_equipped(lf_entity_get_effects(owner)) &&
	    lf_effects_fill_soul_trap(owner, lf_enemy_get_mobile_id(LF_ENEMY(target)), TRUE))
		lf_session_post_message(session, LF_EFFECTS_B_MSG_TRAP_SUCCESS);
	return amount;
}

/* ================================================================== */
/* Teleport (DFU Teleport.cs)                                          */

#define TELEPORT_CHOICE_ANCHOR   (0)
#define TELEPORT_CHOICE_TELEPORT (1)

#define LF_TYPE_TELEPORT_EFFECT (lf_teleport_effect_get_type())
G_DECLARE_FINAL_TYPE(LfTeleportEffect, lf_teleport_effect, LF, TELEPORT_EFFECT, LfChoiceEffect)

/*
 * The anchor (DFU PlayerPositionData_v1): the world's space
 * (lf_world_save_state()), its key, the feet in that space's engine
 * frame (interiors and dungeons) or as the offset from a map pixel's
 * origin (exteriors, where the floating origin moves), and the look.
 */
struct _LfTeleportEffect {
	LfChoiceEffect parent_instance;

	gboolean  has_anchor;
	GVariant *world;        /* lf_world_save_state(), owned */
	gchar    *space_key;
	gfloat    feet[3];
	gboolean  exterior;
	gint      map_x;
	gint      map_y;
	gfloat    offset[3];
	gfloat    yaw;
	gfloat    pitch;
};

G_DEFINE_FINAL_TYPE(LfTeleportEffect, lf_teleport_effect, LF_TYPE_CHOICE_EFFECT)

static void
teleport_clear_anchor(LfTeleportEffect *self)
{
	self->has_anchor = FALSE;
	g_clear_pointer(&self->world, g_variant_unref);
	g_clear_pointer(&self->space_key, g_free);
}

static void
lf_teleport_effect_finalize(GObject *object)
{
	teleport_clear_anchor(LF_TELEPORT_EFFECT(object));
	G_OBJECT_CLASS(lf_teleport_effect_parent_class)->finalize(object);
}

/* the session of a player host, else NULL */
static LfSession *
player_session(LfEffect *effect)
{
	LfEffectManager *manager;
	LfSession *session;

	manager = lf_effect_get_manager(effect);
	session = manager != NULL ? lf_effect_manager_get_session(manager) : NULL;
	if (session == NULL || lf_session_get_player(session) == NULL ||
	    LF_ENTITY(lf_session_get_player(session)) != lf_effect_get_entity(effect))
		return NULL;
	return session;
}

/* DFU PromptPlayer: the player only */
static void
teleport_start(
	LfEffect        *effect,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LF_EFFECT_CLASS(lf_teleport_effect_parent_class)->start(effect, manager, caster);
	if (lf_effects_b_host_is_player(effect))
		lf_choice_effect_set_pending(LF_CHOICE_EFFECT(effect), TRUE);
}

/* the anchor keeps its effect (and its bundle) alive */
static gint
teleport_remove_round(LfEffect *effect)
{
	if (LF_TELEPORT_EFFECT(effect)->has_anchor) {
		if (lf_effect_get_rounds_remaining(effect) < 1)
			lf_effect_set_rounds_remaining(effect, 1);
		return lf_effect_get_rounds_remaining(effect);
	}
	return LF_EFFECT_CLASS(lf_teleport_effect_parent_class)->remove_round(effect);
}

/* DFU End: the anchor goes with the effect */
static void
teleport_end(LfEffect *effect)
{
	teleport_clear_anchor(LF_TELEPORT_EFFECT(effect));
	lf_effect_set_rounds_remaining(effect, 0);
	LF_EFFECT_CLASS(lf_teleport_effect_parent_class)->end(effect);
}

static GPtrArray *
teleport_get_choices(LfChoiceEffect *self)
{
	GPtrArray *labels;

	(void)self;
	labels = g_ptr_array_new_with_free_func(g_free);
	g_ptr_array_add(labels, g_strdup("Anchor"));
	g_ptr_array_add(labels, g_strdup("Teleport"));
	return labels;
}

/* the effect holding the host's anchor, NULL without one */
static LfTeleportEffect *
find_anchor(LfEffectManager *manager)
{
	guint b;

	for (b = 0; b < lf_effect_manager_get_bundle_count(manager); b++) {
		LfLiveBundle *bundle;
		guint e;

		bundle = lf_effect_manager_get_bundle(manager, b);
		for (e = 0; e < lf_live_bundle_get_effect_count(bundle); e++) {
			LfEffect *effect;

			effect = lf_live_bundle_get_effect(bundle, e);
			if (LF_IS_TELEPORT_EFFECT(effect) && LF_TELEPORT_EFFECT(effect)->has_anchor &&
			    !lf_effect_has_ended(effect))
				return LF_TELEPORT_EFFECT(effect);
		}
	}
	return NULL;
}

/* the anchor holder is done: no anchor, no rounds */
static void
release_anchor(LfTeleportEffect *holder)
{
	teleport_clear_anchor(holder);
	lf_effect_set_rounds_remaining(LF_EFFECT(holder), 0);
}

/*
 * anchor_state:
 * The anchor's place as lf_world_save_state() records it, without the
 * quests' dungeon layout pins: those are the game's state now, which a
 * Recall must not roll back (lf_world_restore_state() keeps the current
 * pins for a state without them).
 */
static GVariant *
anchor_state(LfWorld *world)
{
	g_autoptr(GVariant) state = NULL;
	GVariantDict dict;

	state = g_variant_take_ref(lf_world_save_state(world));
	g_variant_dict_init(&dict, state);
	g_variant_dict_remove(&dict, "layout-pins");
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

/* DFU SetAnchor: the player's position becomes the anchor */
static gboolean
teleport_set_anchor(
	LfTeleportEffect  *self,
	LfSession         *session,
	GError           **error
){
	LfTeleportEffect *old;
	LfWorld *world;
	LfSpace space;

	world = lf_session_get_world(session);
	space = world != NULL ? lf_world_get_space(world) : LF_SPACE_NONE;
	if (space == LF_SPACE_NONE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "Teleport: there is no place to anchor to");
		return FALSE;
	}

	/* one anchor per player: a new one replaces the old */
	old = find_anchor(lf_effect_get_manager(LF_EFFECT(self)));
	if (old != NULL && old != self)
		release_anchor(old);

	teleport_clear_anchor(self);
	self->world = anchor_state(world);
	self->space_key = lf_world_get_space_key(world);
	lf_session_get_player_position(session, self->feet);
	lf_session_get_player_look(session, &self->yaw, &self->pitch);
	self->exterior = space == LF_SPACE_EXTERIOR && lf_world_get_overworld(world) != NULL;
	if (self->exterior) {
		LfStreamingPlan *plan;
		gfloat origin[3];

		plan = lf_overworld_get_streaming_plan(lf_world_get_overworld(world));
		lf_streaming_plan_engine_to_map_pixel(plan, self->feet, &self->map_x, &self->map_y);
		lf_streaming_plan_get_map_pixel_origin(plan, self->map_x, self->map_y, origin);
		self->offset[0] = self->feet[0] - origin[0];
		self->offset[1] = self->feet[1] - origin[1];
		self->offset[2] = self->feet[2] - origin[2];
	}
	self->has_anchor = TRUE;
	lf_effect_set_rounds_remaining(LF_EFFECT(self), 1);
	lf_effects_b_message(LF_EFFECT(self), LF_EFFECTS_B_MSG_ANCHOR_SET);
	return TRUE;
}

/*
 * DFU TeleportPlayer: inside the same building or dungeon only the
 * position changes; anywhere else the anchor's space is rebuilt through
 * the world's normal transitions (lf_world_restore_state(), as a load)
 * and the player placed afterwards.
 */
static gboolean
teleport_to_anchor(
	LfTeleportEffect  *holder,
	LfSession         *session,
	GError           **error
){
	g_autofree gchar *here = NULL;
	LfWorld *world;
	gfloat feet[3];

	world = lf_session_get_world(session);
	if (world == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Teleport: no world");
		return FALSE;
	}
	here = lf_world_get_space_key(world);
	if (holder->exterior || g_strcmp0(here, holder->space_key) != 0) {
		if (!lf_world_restore_state(world, holder->world, error))
			return FALSE;
	}
	memcpy(feet, holder->feet, sizeof(feet));
	if (holder->exterior && lf_world_get_overworld(world) != NULL) {
		gfloat origin[3];

		lf_streaming_plan_get_map_pixel_origin(
			lf_overworld_get_streaming_plan(lf_world_get_overworld(world)), holder->map_x,
			holder->map_y, origin);
		feet[0] = origin[0] + holder->offset[0];
		feet[1] = origin[1] + holder->offset[1];
		feet[2] = origin[2] + holder->offset[2];
	}
	lf_session_teleport_player(session, feet);
	lf_session_set_player_look(session, holder->yaw, holder->pitch);
	if (lf_session_get_player(session) != NULL)
		lf_entity_set_position(LF_ENTITY(lf_session_get_player(session)), feet);
	return TRUE;
}

static gboolean
teleport_choose(
	LfChoiceEffect  *choice,
	guint            index,
	GError         **error
){
	LfTeleportEffect *self;
	LfTeleportEffect *holder;
	LfSession *session;
	gboolean ok;

	self = LF_TELEPORT_EFFECT(choice);
	session = player_session(LF_EFFECT(self));
	/* the prompt closes whatever happens (DFU sender.CloseWindow) */
	lf_choice_effect_set_pending(choice, FALSE);
	if (session == NULL) {
		lf_effect_set_rounds_remaining(LF_EFFECT(self), 0);
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "Teleport: only the session's player teleports");
		return FALSE;
	}
	if (index == TELEPORT_CHOICE_ANCHOR) {
		ok = teleport_set_anchor(self, session, error);
		if (!ok)
			lf_effect_set_rounds_remaining(LF_EFFECT(self), 0);
		return ok;
	}

	/* teleport: an anchor must exist (DFU message 4001) */
	lf_effect_set_rounds_remaining(LF_EFFECT(self), 0);
	holder = find_anchor(lf_effect_get_manager(LF_EFFECT(self)));
	if (holder == NULL) {
		lf_effects_b_message(LF_EFFECT(self), LF_EFFECTS_B_MSG_NO_ANCHOR);
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Teleport: no anchor is set");
		return FALSE;
	}
	ok = teleport_to_anchor(holder, session, error);
	/* the anchor is used up (DFU AnchorPosition = null), even on failure */
	release_anchor(holder);
	return ok;
}

/* DFU SaveData_v1 (the anchor) */
static GVariant *
teleport_save_data(LfEffect *effect)
{
	LfTeleportEffect *self;
	GVariantDict dict;

	self = LF_TELEPORT_EFFECT(effect);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "anchor", "b", self->has_anchor);
	if (self->has_anchor) {
		g_variant_dict_insert_value(&dict, "world", self->world);
		g_variant_dict_insert(&dict, "space-key", "s", self->space_key != NULL ?
		                      self->space_key : "");
		g_variant_dict_insert(&dict, "feet", "(ddd)", (gdouble)self->feet[0],
		                      (gdouble)self->feet[1], (gdouble)self->feet[2]);
		g_variant_dict_insert(&dict, "exterior", "b", self->exterior);
		g_variant_dict_insert(&dict, "map", "(ii)", (gint32)self->map_x, (gint32)self->map_y);
		g_variant_dict_insert(&dict, "offset", "(ddd)", (gdouble)self->offset[0],
		                      (gdouble)self->offset[1], (gdouble)self->offset[2]);
		g_variant_dict_insert(&dict, "look", "(dd)", (gdouble)self->yaw, (gdouble)self->pitch);
	}
	return g_variant_dict_end(&dict);
}

static gboolean
teleport_restore_data(
	LfEffect  *effect,
	GVariant  *data,
	GError   **error
){
	LfTeleportEffect *self;
	g_autoptr(GVariant) world = NULL;
	const gchar *key;
	gboolean anchor;
	gboolean exterior;
	gdouble f[3];
	gdouble o[3];
	gdouble look[2];
	gint32 map[2];

	self = LF_TELEPORT_EFFECT(effect);
	teleport_clear_anchor(self);
	if (data == NULL)
		return TRUE;
	if (!g_variant_is_of_type(data, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "Teleport: save data of type %s, expected a{sv}",
		            g_variant_get_type_string(data));
		return FALSE;
	}
	if (!g_variant_lookup(data, "anchor", "b", &anchor) || !anchor)
		return TRUE;
	world = g_variant_lookup_value(data, "world", G_VARIANT_TYPE_VARDICT);
	if (world == NULL || !g_variant_lookup(data, "space-key", "&s", &key) ||
	    !g_variant_lookup(data, "feet", "(ddd)", &f[0], &f[1], &f[2]) ||
	    !g_variant_lookup(data, "exterior", "b", &exterior) ||
	    !g_variant_lookup(data, "map", "(ii)", &map[0], &map[1]) ||
	    !g_variant_lookup(data, "offset", "(ddd)", &o[0], &o[1], &o[2]) ||
	    !g_variant_lookup(data, "look", "(dd)", &look[0], &look[1])) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "Teleport: the saved anchor is incomplete");
		return FALSE;
	}
	if (!isfinite(f[0]) || !isfinite(f[1]) || !isfinite(f[2]) || !isfinite(o[0]) ||
	    !isfinite(o[1]) || !isfinite(o[2]) || !isfinite(look[0]) || !isfinite(look[1])) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "Teleport: the saved anchor is not finite");
		return FALSE;
	}
	self->world = g_steal_pointer(&world);
	self->space_key = g_strdup(key);
	self->feet[0] = (gfloat)f[0];
	self->feet[1] = (gfloat)f[1];
	self->feet[2] = (gfloat)f[2];
	self->exterior = exterior;
	self->map_x = map[0];
	self->map_y = map[1];
	self->offset[0] = (gfloat)o[0];
	self->offset[1] = (gfloat)o[1];
	self->offset[2] = (gfloat)o[2];
	self->yaw = (gfloat)look[0];
	self->pitch = (gfloat)look[1];
	self->has_anchor = TRUE;
	if (lf_effect_get_rounds_remaining(effect) < 1)
		lf_effect_set_rounds_remaining(effect, 1);
	return TRUE;
}

static void
lf_teleport_effect_class_init(LfTeleportEffectClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_teleport_effect_finalize;
	LF_EFFECT_CLASS(klass)->start = teleport_start;
	LF_EFFECT_CLASS(klass)->end = teleport_end;
	LF_EFFECT_CLASS(klass)->remove_round = teleport_remove_round;
	LF_EFFECT_CLASS(klass)->save_data = teleport_save_data;
	LF_EFFECT_CLASS(klass)->restore_data = teleport_restore_data;
	LF_CHOICE_EFFECT_CLASS(klass)->get_choices = teleport_get_choices;
	LF_CHOICE_EFFECT_CLASS(klass)->choose = teleport_choose;
}

static void
lf_teleport_effect_init(LfTeleportEffect *self)
{
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(LF_EFFECT(self));
	lf_effect_properties_set_key(props, LF_EFFECTS_B_KEY_TELEPORT);
	props->classic_key = lf_magic_make_classic_key(43, LF_MAGIC_SUBGROUP_NONE,
	                                               LF_MAGIC_FAMILY_SPELLS);
	lf_effect_properties_set_names(props, "Teleport", NULL);
	props->spellmaker_text = 1602;
	props->spellbook_text = 1302;
	props->allowed_targets = LF_EFFECT_TARGET_CASTER;
	props->allowed_elements = LF_EFFECT_ELEMENT_MAGIC;
	props->allowed_stations = LF_MAGIC_STATION_SPELLMAKER;
	props->show_spell_icon = FALSE;
	props->magic_skill = LF_SKILL_MYSTICISM;
}

gboolean
lf_effects_has_teleport_anchor(LfEffectManager *manager)
{
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), FALSE);

	return find_anchor(manager) != NULL;
}

/* ================================================================== */

void
lf_effects_register_mysticism(LfEffectRegistry *registry)
{
	g_return_if_fail(LF_IS_EFFECT_REGISTRY(registry));

	/* DFU's directory order */
	lf_effects_register_one(registry, LF_TYPE_COMPREHEND_LANGUAGES_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_CREATE_ITEM_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_DISPEL_DAEDRA_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_DISPEL_MAGIC_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_DISPEL_UNDEAD_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_LOCK_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_OPEN_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_SILENCE_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_SOUL_TRAP_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_TELEPORT_EFFECT);
}
