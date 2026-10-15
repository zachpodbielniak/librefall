/*
 * lf-character-document.c - the character a character creation builds
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The reference-counted record (U4.0: new, ref, unref, deep copy,
 * setters) and, from U4.2 (m4-chargen), its validation and the player
 * it builds: a port of Daggerfall Unity's PlayerEntity.AssignCharacter,
 * StartGameBehaviour.StartNewCharacter's character part (biography
 * effects, starting equipment, the starting level-up skill sum),
 * ItemHelper.AssignStartingGear (through LfItemBuilder) and
 * BiogFile.ApplyPlayerEffect / GetSkillEffects (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop).  Starting spells
 * arrive with magic (M5), faction reputation effects with factions
 * (M6).  See docs/ui/chargen.org and docs/licenses.org.
 */

#include "librefall.h"
#include "ui/windows/chargen/lf-chargen-private.h"

#include <string.h>

/* torches DFU adds with PlayerTorchFromItems (UselessItems2.Torch) */
#define LF_CHARACTER_TORCH_TEMPLATE (247)
#define LF_CHARACTER_TORCH_COUNT    (5)

/* starting gold (ItemHelper.AssignStartingGear) without the item tables */
#define LF_CHARACTER_STARTING_GOLD  (100)

/* ArmorMaterialTypes.Iron: weapon material m maps to iron + m */
#define LF_CHARACTER_ARMOR_IRON     (0x0200)

G_DEFINE_BOXED_TYPE(LfCharacterDocument, lf_character_document,
                    lf_character_document_ref, lf_character_document_unref)

/*
 * lf_character_document_new:
 * Everything zero except the fields whose "empty" value is not 0.
 */
LfCharacterDocument *
lf_character_document_new(void)
{
	LfCharacterDocument *self;

	self = g_new0(LfCharacterDocument, 1);
	self->ref_count = 1;
	self->race = LF_RACE_NONE;
	self->gender = LF_MOBILE_GENDER_MALE;
	self->class_index = LF_CHARACTER_DOCUMENT_NO_CLASS;
	self->reflexes = LF_REFLEXES_AVERAGE;
	return self;
}

LfCharacterDocument *
lf_character_document_ref(LfCharacterDocument *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(self->ref_count > 0, NULL);

	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_character_document_unref(LfCharacterDocument *self)
{
	if (self == NULL)
		return;
	g_return_if_fail(self->ref_count > 0);

	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_clear_pointer(&self->career, lf_career_unref);
	g_free(self->name);
	g_strfreev(self->biography_effects);
	g_strfreev(self->backstory);
	g_free(self);
}

/*
 * lf_character_document_copy:
 * A plain struct copy first, then every owned pointer replaced by its
 * own copy, so the two records share nothing.
 */
LfCharacterDocument *
lf_character_document_copy(const LfCharacterDocument *self)
{
	LfCharacterDocument *copy;

	g_return_val_if_fail(self != NULL, NULL);

	copy = (LfCharacterDocument *)g_memdup2(self, sizeof(LfCharacterDocument));
	copy->ref_count = 1;
	copy->career = self->career != NULL ? lf_career_copy(self->career) : NULL;
	copy->name = g_strdup(self->name);
	copy->biography_effects = g_strdupv(self->biography_effects);
	copy->backstory = g_strdupv(self->backstory);
	return copy;
}

void
lf_character_document_set_career(
	LfCharacterDocument *self,
	LfCareer            *career,
	gint                 class_index,
	gboolean             is_custom
){
	LfCareer *old;

	g_return_if_fail(self != NULL);

	old = self->career;
	self->career = career != NULL ? lf_career_ref(career) : NULL;
	if (old != NULL)
		lf_career_unref(old);
	self->class_index = class_index;
	self->is_custom = is_custom;
}

void
lf_character_document_set_name(
	LfCharacterDocument *self,
	const gchar         *name
){
	g_return_if_fail(self != NULL);

	g_free(self->name);
	self->name = g_strdup(name);
}

void
lf_character_document_set_biography(
	LfCharacterDocument *self,
	const gchar * const *effects,
	const gchar * const *backstory
){
	gchar **old_effects;
	gchar **old_backstory;

	g_return_if_fail(self != NULL);

	/* copy first: the arguments may point into the record itself */
	old_effects = self->biography_effects;
	old_backstory = self->backstory;
	self->biography_effects = g_strdupv((gchar **)effects);
	self->backstory = g_strdupv((gchar **)backstory);
	g_strfreev(old_effects);
	g_strfreev(old_backstory);
}

/* whether @name is a finished character name */
static gboolean
valid_name(const gchar *name)
{
	const gchar *p;
	glong length;

	if (name == NULL || !g_utf8_validate(name, -1, NULL))
		return FALSE;
	length = g_utf8_strlen(name, -1);
	if (length < 1 || length > LF_CHARGEN_MAX_NAME_LENGTH)
		return FALSE;
	if (g_ascii_isspace(name[0]) || g_ascii_isspace(name[strlen(name) - 1]))
		return FALSE;
	for (p = name; *p != '\0'; p = g_utf8_next_char(p)) {
		if (!g_unichar_isprint(g_utf8_get_char(p)))
			return FALSE;
	}
	return TRUE;
}

/*
 * lf_character_document_validate:
 * The checks in the order the header lists them; the first problem is
 * the error.
 */
gboolean
lf_character_document_validate(
	const LfCharacterDocument  *self,
	GError                    **error
){
	guint i;

	g_return_val_if_fail(self != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->race < LF_RACE_BRETON || self->race > LF_RACE_ARGONIAN) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "character: no race chosen");
		return FALSE;
	}
	if (self->gender != LF_MOBILE_GENDER_MALE && self->gender != LF_MOBILE_GENDER_FEMALE) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "character: no gender chosen");
		return FALSE;
	}
	if (self->career == NULL || self->class_index < 0 || self->class_index > 17) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "character: no class chosen");
		return FALSE;
	}
	if (!valid_name(self->name)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "character: the name must be 1 to %d printable characters",
		            LF_CHARGEN_MAX_NAME_LENGTH);
		return FALSE;
	}
	if (self->face_index < 0 || self->face_index >= LF_CHARGEN_FACE_COUNT) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "character: face %d is out of range",
		            self->face_index);
		return FALSE;
	}
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++) {
		if (self->working_attributes[i] < 1 ||
		    self->working_attributes[i] > LF_FORMULAS_MAX_STAT_VALUE ||
		    self->starting_attributes[i] < 1 ||
		    self->starting_attributes[i] > self->working_attributes[i]) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "character: attribute %u is out of range (%d, rolled %d)", i,
			            self->working_attributes[i], self->starting_attributes[i]);
			return FALSE;
		}
	}
	for (i = 0; i < LF_SKILL_COUNT; i++) {
		if (self->working_skills[i] < 0 || self->working_skills[i] > 100 ||
		    self->starting_skills[i] < 0 || self->starting_skills[i] > self->working_skills[i]) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "character: skill %u is out of range (%d, rolled %d)", i,
			            self->working_skills[i], self->starting_skills[i]);
			return FALSE;
		}
	}
	if (self->bonus_attribute_points != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "character: %d bonus attribute points are not distributed",
		            self->bonus_attribute_points);
		return FALSE;
	}
	if (self->reflexes < LF_REFLEXES_VERY_HIGH || self->reflexes > LF_REFLEXES_VERY_LOW) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "character: no reflexes chosen");
		return FALSE;
	}
	if (self->max_health < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "character: negative maximum health");
		return FALSE;
	}
	for (i = 0; i < LF_SOCIAL_GROUP_COUNT; i++) {
		if (self->reputation[i] < -100 || self->reputation[i] > 100) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "character: reputation %d is out of range", self->reputation[i]);
			return FALSE;
		}
	}
	return TRUE;
}

/* BiogFile.GetSkillEffects */
void
lf_character_document_skill_effects(
	const LfCharacterDocument *self,
	gint                      *out_skills
){
	guint i;

	g_return_if_fail(self != NULL);
	g_return_if_fail(out_skills != NULL);

	memset(out_skills, 0, sizeof(gint) * LF_SKILL_COUNT);
	for (i = 0; self->biography_effects != NULL && self->biography_effects[i] != NULL; i++) {
		g_autoptr(LfBiogEffect) effect = NULL;

		effect = lf_biog_effect_parse(self->biography_effects[i], NULL);
		if (effect != NULL && effect->kind == LF_BIOG_EFFECT_SKILL && effect->id >= 0 &&
		    effect->id < LF_SKILL_COUNT)
			out_skills[effect->id] += effect->value;
	}
}

/* the session's random source, or @fallback */
static LfRandom *
random_of(
	LfSession *session,
	LfRandom  *fallback
){
	LfRandom *random;

	random = lf_session_get_random(session);
	return random != NULL ? random : fallback;
}

/* ApplyPlayerEffect's IT: weapons and armour by group index, books, items */
static gboolean
add_item(
	LfPlayer            *player,
	LfSession           *session,
	const LfBiogEffect  *effect,
	GError             **error
){
	g_autoptr(LfItem) item = NULL;
	g_autoptr(LfRandom) fallback = NULL;
	LfItemTemplateTable *templates;
	LfMobileGender gender;
	LfRandom *random;
	gint template_index;
	gint material;

	templates = lf_session_get_item_templates(session);
	if (templates == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "\"%s\": no item templates (FALL.EXE) to create it", effect->raw);
		return FALSE;
	}
	fallback = lf_random_new(0);
	random = random_of(session, fallback);
	gender = lf_entity_get_gender(LF_ENTITY(player));
	switch ((LfItemGroup)effect->id) {
	case LF_ITEM_GROUP_WEAPONS:
		template_index = lf_item_template_table_lookup(templates, LF_ITEM_GROUP_WEAPONS,
		                                               effect->value);
		item = lf_item_builder_create_weapon(templates, template_index, effect->extra, gender,
		                                     random, error);
		break;
	case LF_ITEM_GROUP_ARMOR:
		/* WeaponToArmorMaterialType: iron .. daedric, anything else leather */
		material = effect->extra >= 0 && effect->extra <= 9
		           ? LF_CHARACTER_ARMOR_IRON + effect->extra : 0;
		template_index = lf_item_template_table_lookup(templates, LF_ITEM_GROUP_ARMOR,
		                                               effect->value);
		item = lf_item_builder_create_armor(templates, template_index, material, gender, random,
		                                    error);
		break;
	case LF_ITEM_GROUP_BOOKS:
		item = lf_item_builder_create_random_book(templates, random);
		if (item == NULL)
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no book template");
		break;
	default:
		item = lf_item_new(templates, (LfItemGroup)effect->id, effect->value, error);
		break;
	}
	if (item == NULL)
		return FALSE;
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(player)), item);
	return TRUE;
}

/* the sign of a GP command as DFU reads it: '+' adds, '-' takes, else nothing */
static gchar
gold_sign(const gchar *raw)
{
	const gchar *p;

	p = raw + 2;
	while (*p == ' ' || *p == '\t')
		p++;
	return *p;
}

/*
 * lf_character_document_apply_effect:
 * BiogFile.ApplyPlayerEffect for one line.
 */
gboolean
lf_character_document_apply_effect(
	LfPlayer     *player,
	LfSession    *session,
	const gchar  *line,
	GError      **error
){
	g_autoptr(LfBiogEffect) effect = NULL;
	LfEntity *entity;
	gint gold;

	g_return_val_if_fail(LF_IS_PLAYER(player), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(line != NULL, FALSE);

	effect = lf_biog_effect_parse(line, error);
	if (effect == NULL)
		return FALSE;
	entity = LF_ENTITY(player);
	switch (effect->kind) {
	case LF_BIOG_EFFECT_SKILL:
		if (effect->id < 0 || effect->id >= LF_SKILL_COUNT) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "\"%s\": no skill %d",
			            effect->raw, effect->id);
			return FALSE;
		}
		lf_entity_set_skill(entity, (LfSkill)effect->id,
		                    CLAMP(lf_entity_get_skill(entity, (LfSkill)effect->id) + effect->value,
		                          0, 100));
		return TRUE;
	case LF_BIOG_EFFECT_GOLD:
		gold = lf_entity_get_gold(entity);
		switch (gold_sign(effect->raw)) {
		case '+':
			gold += ABS(effect->value);
			break;
		case '-':
			gold = MAX(gold - ABS(effect->value), 0);
			break;
		default:
			break;
		}
		lf_entity_set_gold(entity, gold);
		return TRUE;
	case LF_BIOG_EFFECT_ITEM:
		return add_item(player, session, effect, error);
	case LF_BIOG_EFFECT_REPUTATION:
		if (effect->id < 0 || effect->id >= LF_SOCIAL_GROUP_COUNT) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "\"%s\": no social group %d",
			            effect->raw, effect->id);
			return FALSE;
		}
		lf_player_set_reputation(player, (LfSocialGroup)effect->id,
		                         lf_player_get_reputation(player, (LfSocialGroup)effect->id) +
		                         effect->value);
		return TRUE;
	case LF_BIOG_EFFECT_RESIST_POISON:
		lf_player_set_biography_modifier(player, LF_BIOGRAPHY_MODIFIER_RESIST_POISON, effect->value);
		return TRUE;
	case LF_BIOG_EFFECT_FATIGUE:
		lf_player_set_biography_modifier(player, LF_BIOGRAPHY_MODIFIER_FATIGUE, effect->value);
		return TRUE;
	case LF_BIOG_EFFECT_REACTION:
		lf_player_set_biography_modifier(player, LF_BIOGRAPHY_MODIFIER_REACTION, effect->value);
		return TRUE;
	case LF_BIOG_EFFECT_RESIST_DISEASE:
		lf_player_set_biography_modifier(player, LF_BIOGRAPHY_MODIFIER_RESIST_DISEASE,
		                                 effect->value);
		return TRUE;
	case LF_BIOG_EFFECT_RESIST_MAGIC:
		lf_player_set_biography_modifier(player, LF_BIOGRAPHY_MODIFIER_RESIST_MAGIC, effect->value);
		return TRUE;
	case LF_BIOG_EFFECT_AVOID_HIT:
		lf_player_set_biography_modifier(player, LF_BIOGRAPHY_MODIFIER_AVOID_HIT, effect->value);
		return TRUE;
	case LF_BIOG_EFFECT_FACTION_REPUTATION:
		/* factions arrive with M6; the line stays in the document */
		g_debug("character: \"%s\": faction reputation waits for the faction system",
		        effect->raw);
		return TRUE;
	case LF_BIOG_EFFECT_TEXT:
	case LF_BIOG_EFFECT_UNSUPPORTED:
		return TRUE;
	case LF_BIOG_EFFECT_UNKNOWN:
	default:
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "\"%s\": unknown biography command",
		            effect->raw);
		return FALSE;
	}
}

/* AssignStartingGear's torches when the torch needs an item */
static void
add_torches(
	LfPlayer            *player,
	LfItemTemplateTable *templates
){
	LfItemGroup group;
	gint group_index;
	guint i;

	group = lf_item_template_table_get_group(templates, LF_CHARACTER_TORCH_TEMPLATE, &group_index);
	if (group == LF_ITEM_GROUP_NONE)
		return;
	for (i = 0; i < LF_CHARACTER_TORCH_COUNT; i++) {
		g_autoptr(LfItem) torch = NULL;

		torch = lf_item_new(templates, group, group_index, NULL);
		if (torch != NULL)
			lf_item_collection_add(lf_entity_get_items(LF_ENTITY(player)), torch);
	}
}

/*
 * lf_character_document_create_player:
 * AssignCharacter (a private copy of the class whose attributes are the
 * working attributes, so the entity's maxima follow them; the working
 * skills; the rolled health), then StartNewCharacter's order: biography
 * effects, starting gear and gold, the starting level-up skill sum.
 */
LfPlayer *
lf_character_document_create_player(
	const LfCharacterDocument  *self,
	LfSession                  *session,
	GError                    **error
){
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfCareer) career = NULL;
	g_autoptr(LfRandom) fallback = NULL;
	LfItemTemplateTable *templates;
	LfEntity *entity;
	LfRandom *random;
	gboolean torches;
	gint health;
	guint i;

	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (!lf_character_document_validate(self, error))
		return NULL;
	fallback = lf_random_new(0);
	random = random_of(session, fallback);
	templates = lf_session_get_item_templates(session);

	/* --- AssignCharacter --- */
	career = lf_career_copy(self->career);
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++)
		career->attributes[i] = self->working_attributes[i];
	player = (LfPlayer *)g_object_new(LF_TYPE_PLAYER, "kind", LF_ENTITY_KIND_PLAYER,
	                                  "gender", self->gender, NULL);
	entity = LF_ENTITY(player);
	lf_entity_set_name(entity, self->name);
	lf_entity_set_career(entity, career);
	lf_entity_set_load_id(entity, LF_ENTITY_PLAYER_LOAD_ID);
	lf_entity_set_team(entity, LF_MOBILE_TEAM_PLAYER_ALLY);
	lf_entity_set_level(entity, 1);
	health = self->max_health > 0 ? self->max_health
	         : lf_formulas_roll_max_health(1, self->working_attributes[LF_ATTRIBUTE_ENDURANCE],
	                                       career->hit_points_per_level, random);
	lf_entity_set_max_health(entity, health);
	lf_entity_apply_career(entity);
	for (i = 0; i < LF_SKILL_COUNT; i++)
		lf_entity_set_skill(entity, (LfSkill)i, self->working_skills[i]);
	lf_entity_set_health(entity, lf_entity_get_max_health(entity));
	lf_player_set_race(player, self->race);
	lf_player_set_face_index(player, self->face_index);
	lf_player_set_reflexes(player, self->reflexes);
	for (i = 0; i < LF_SOCIAL_GROUP_COUNT; i++)
		lf_player_set_reputation(player, (LfSocialGroup)i, self->reputation[i]);

	/* --- BiogFile.ApplyEffects: a bad line is logged and skipped, as DFU --- */
	for (i = 0; self->biography_effects != NULL && self->biography_effects[i] != NULL; i++) {
		g_autoptr(GError) local = NULL;

		if (!lf_character_document_apply_effect(player, session, self->biography_effects[i],
		                                        &local))
			g_debug("character: biography effect skipped: %s", local->message);
	}

	/* --- AssignStartingEquipment: clothes, spellbook, weapon, 100 gold --- */
	if (templates != NULL) {
		g_autoptr(GError) local = NULL;

		if (!lf_item_builder_assign_starting_gear(templates, entity,
		                                          self->is_custom ? -1 : self->class_index, FALSE,
		                                          random, &local)) {
			g_debug("character: no starting gear: %s", local->message);
			lf_entity_set_gold(entity, lf_entity_get_gold(entity) + LF_CHARACTER_STARTING_GOLD);
		}
		torches = FALSE;
		g_object_get(lf_session_get_config(session), "enhancements-player-torch-from-items",
		             &torches, NULL);
		if (torches)
			add_torches(player, templates);
	} else {
		lf_entity_set_gold(entity, lf_entity_get_gold(entity) + LF_CHARACTER_STARTING_GOLD);
	}

	/* --- the starting level-up skill sum, from the final skills --- */
	lf_player_set_starting_level_up_skill_sum(player, lf_player_get_level_up_skill_sum(player));
	return (LfPlayer *)g_steal_pointer(&player);
}
