/*
 * lf-entity.h - base of everything that fights: player, enemies, NPCs
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0); implemented by U3.3 (entities).  Ports the
 * statistics side of Daggerfall Unity's DaggerfallEntity (MIT); see
 * docs/entity/entities.org and docs/licenses.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ENTITY_H
#define LF_ENTITY_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "formats/lf-class-file.h"

G_BEGIN_DECLS

#define LF_TYPE_ENTITY (lf_entity_get_type())

G_DECLARE_DERIVABLE_TYPE(LfEntity, lf_entity, LF, ENTITY, GObject)

/**
 * LfEntityClass:
 * @parent_class: the parent class
 * @die: default handler of #LfEntity::died's work: subclasses mark
 *   themselves dead (the base sets health 0 and the dead flag)
 * @save_state: adds the subclass's fields to the state dictionary built
 *   by lf_entity_save_state()
 * @restore_state: reads them back; return %FALSE with @error on bad data
 *
 * Virtual methods of #LfEntity.
 */
struct _LfEntityClass {
	GObjectClass parent_class;

	void     (*die)           (LfEntity      *self,
	                           LfEntity      *killer);
	void     (*save_state)    (LfEntity      *self,
	                           GVariantDict  *dict);
	gboolean (*restore_state) (LfEntity      *self,
	                           GVariantDict  *dict,
	                           GError       **error);

	/*< private >*/
	gpointer padding[8];
};

/**
 * LfEntity:
 *
 * Statistics and state shared by every combatant: kind, name, career
 * (#LfCareer), level, the eight attributes, the 35 skills, health,
 * fatigue and magicka (current and maximum, integers as in classic),
 * armor values per #LfBodyPart, team, gender, an inventory
 * (#LfItemCollection) with its equipment (#LfEquipTable), gold, an
 * engine-space position and heading, and a stable load id for saves.
 *
 * Damage goes through lf_entity_damage(): the %LF_HOOK_DAMAGE transform
 * hook may change the amount, the result is applied, #LfEntity::damaged
 * fires, and an entity whose health reaches 0 dies (lf_entity_die():
 * the die vfunc, #LfEntity::died, then %LF_HOOK_ENTITY_DIED; for the player
 * the session then calls lf_death_handle(), which emits
 * %LF_HOOK_PLAYER_DIED).  Entities are GPU-free; the session's
 * #LfEntityManager owns the enemies, the session owns the #LfPlayer.
 *
 * Signals:
 *
 * - #LfEntity::damaged (amount int, source #LfDamageSource, attacker
 *   #LfEntity or %NULL), after health changed;
 * - #LfEntity::died (killer #LfEntity or %NULL), once;
 * - #LfEntity::vitals-changed, whenever health, fatigue or magicka
 *   (current or maximum) changed.
 */

/**
 * lf_entity_get_kind:
 * @self: an #LfEntity
 *
 * Returns: what the entity is
 */
LfEntityKind
lf_entity_get_kind(LfEntity *self);

/**
 * lf_entity_get_name:
 * @self: an #LfEntity
 *
 * Returns: (transfer none): the display name ("Rat", the player's name)
 */
const gchar *
lf_entity_get_name(LfEntity *self);

/**
 * lf_entity_set_name:
 * @self: an #LfEntity
 * @name: a display name
 */
void
lf_entity_set_name(
	LfEntity    *self,
	const gchar *name
);

/**
 * lf_entity_get_career:
 * @self: an #LfEntity
 *
 * Returns: (transfer none) (nullable): the class or monster career
 */
LfCareer *
lf_entity_get_career(LfEntity *self);

/**
 * lf_entity_set_career:
 * @self: an #LfEntity
 * @career: (nullable): a career; a reference is kept
 *
 * Only sets the career; lf_entity_apply_career() copies its attributes.
 */
void
lf_entity_set_career(
	LfEntity *self,
	LfCareer *career
);

/**
 * lf_entity_apply_career:
 * @self: an #LfEntity
 *
 * Sets the attributes from the career and the skills as Daggerfall
 * Unity's `DaggerfallEntity.SetEntityDefaults` / enemy class setup do
 * (primary, major, minor skill starting values from the level).
 */
void
lf_entity_apply_career(LfEntity *self);

/**
 * lf_entity_get_level:
 * @self: an #LfEntity
 *
 * Returns: the level (1 ..)
 */
gint
lf_entity_get_level(LfEntity *self);

/**
 * lf_entity_set_level:
 * @self: an #LfEntity
 * @level: a level, at least 1
 */
void
lf_entity_set_level(
	LfEntity *self,
	gint      level
);

/**
 * lf_entity_get_attribute:
 * @self: an #LfEntity
 * @attribute: an attribute
 *
 * The live value (DFU `GetLiveStatValue`): the permanent value plus the
 * modifier of the entity's live effects
 * (lf_effect_manager_get_stat_mod()), clamped to 0 ..
 * %LF_FORMULAS_MAX_STAT_VALUE plus the maximum's modifier.  A live value
 * of 0 kills the entity (#LfEffectManager).
 *
 * Returns: the live value
 */
gint
lf_entity_get_attribute(
	LfEntity    *self,
	LfAttribute  attribute
);

/**
 * lf_entity_get_permanent_attribute:
 * @self: an #LfEntity
 * @attribute: an attribute
 *
 * Returns: the permanent value
 */
gint
lf_entity_get_permanent_attribute(
	LfEntity    *self,
	LfAttribute  attribute
);

/**
 * lf_entity_set_permanent_attribute:
 * @self: an #LfEntity
 * @attribute: an attribute
 * @value: the value, clamped to 1 .. %LF_FORMULAS_MAX_STAT_VALUE
 *
 * Strength and Endurance set the maximum fatigue ((STR + END) x 64),
 * Intelligence and the career the maximum magicka, as Daggerfall Unity
 * derives them: changing one recomputes the maximum (current values
 * stay, clamped to it) and emits #LfEntity::vitals-changed.
 */
void
lf_entity_set_permanent_attribute(
	LfEntity    *self,
	LfAttribute  attribute,
	gint         value
);

/**
 * lf_entity_get_skill:
 * @self: an #LfEntity
 * @skill: a skill (not %LF_SKILL_NONE)
 *
 * Returns: the live skill value: permanent (past 100 the softcap's
 *   lf_skill_softcap_effective(), M11) plus the live effects' modifier
 *   (lf_effect_manager_get_skill_mod())
 */
gint
lf_entity_get_skill(
	LfEntity *self,
	LfSkill   skill
);

/**
 * lf_entity_get_base_skill:
 * @self: an #LfEntity
 * @skill: a skill (not %LF_SKILL_NONE)
 *
 * The permanent value as stored (0 .. %LF_SKILL_HARD_CAP; M11), without
 * the softcap's effective mapping and the effects' modifier: what the
 * skill checks raise and the character windows print.
 *
 * Returns: the permanent skill value
 */
gint
lf_entity_get_base_skill(
	LfEntity *self,
	LfSkill   skill
);

/**
 * lf_entity_set_skill:
 * @self: an #LfEntity
 * @skill: a skill
 * @value: the permanent value, clamped to 0 .. %LF_SKILL_HARD_CAP (100
 *   before M11; past 100 only with `progression.softcap`)
 */
void
lf_entity_set_skill(
	LfEntity *self,
	LfSkill   skill,
	gint      value
);

/**
 * lf_entity_get_health:
 * @self: an #LfEntity
 *
 * Returns: current health
 */
gint
lf_entity_get_health(LfEntity *self);

/**
 * lf_entity_get_max_health:
 * @self: an #LfEntity
 *
 * Capped by a positive %LF_EFFECT_MODIFIER_MAX_HEALTH_LIMITER of the
 * live effects (DFU `MaxHealthLimiter`).
 *
 * Returns: maximum health
 */
gint
lf_entity_get_max_health(LfEntity *self);

/**
 * lf_entity_set_health:
 * @self: an #LfEntity
 * @health: current health, clamped to 0 .. maximum; never kills (use
 *   lf_entity_damage() or lf_entity_die())
 */
void
lf_entity_set_health(
	LfEntity *self,
	gint      health
);

/**
 * lf_entity_set_max_health:
 * @self: an #LfEntity
 * @max_health: maximum health, at least 1; current health is clamped
 */
void
lf_entity_set_max_health(
	LfEntity *self,
	gint      max_health
);

/**
 * lf_entity_get_fatigue:
 * @self: an #LfEntity
 *
 * Returns: current fatigue (classic units: 64 per point shown)
 */
gint
lf_entity_get_fatigue(LfEntity *self);

/**
 * lf_entity_get_max_fatigue:
 * @self: an #LfEntity
 *
 * Returns: maximum fatigue (`(Strength + Endurance) * 64`)
 */
gint
lf_entity_get_max_fatigue(LfEntity *self);

/**
 * lf_entity_set_fatigue:
 * @self: an #LfEntity
 * @fatigue: current fatigue, clamped
 */
void
lf_entity_set_fatigue(
	LfEntity *self,
	gint      fatigue
);

/**
 * lf_entity_get_magicka:
 * @self: an #LfEntity
 *
 * Returns: current spell points
 */
gint
lf_entity_get_magicka(LfEntity *self);

/**
 * lf_entity_get_max_magicka:
 * @self: an #LfEntity
 *
 * Returns: maximum spell points, with the live effects'
 *   %LF_EFFECT_MODIFIER_MAX_MAGICKA added (DFU `MaxMagicka`)
 */
gint
lf_entity_get_max_magicka(LfEntity *self);

/**
 * lf_entity_set_magicka:
 * @self: an #LfEntity
 * @magicka: current spell points, clamped
 */
void
lf_entity_set_magicka(
	LfEntity *self,
	gint      magicka
);

/**
 * lf_entity_get_vital_fractions:
 * @self: an #LfEntity
 * @out_health: (out) (optional): health fraction 0..1
 * @out_fatigue: (out) (optional): fatigue fraction 0..1
 * @out_magicka: (out) (optional): magicka fraction 0..1 (0 without magicka)
 *
 * What the HUD bars show (lf_ui_hud_set_vitals()).
 */
void
lf_entity_get_vital_fractions(
	LfEntity *self,
	gfloat   *out_health,
	gfloat   *out_fatigue,
	gfloat   *out_magicka
);

/**
 * lf_entity_get_armor_value:
 * @self: an #LfEntity
 * @part: a body part
 *
 * Returns: armor value of @part (classic: lower is better, 100 bare)
 */
gint
lf_entity_get_armor_value(
	LfEntity   *self,
	LfBodyPart  part
);

/**
 * lf_entity_set_armor_value:
 * @self: an #LfEntity
 * @part: a body part
 * @value: the armor value
 */
void
lf_entity_set_armor_value(
	LfEntity   *self,
	LfBodyPart  part,
	gint        value
);

/**
 * lf_entity_get_tolerance:
 * @self: an #LfEntity
 * @resistance: an effect kind
 *
 * Returns: the career's tolerance (%LF_TOLERANCE_NORMAL without career)
 */
LfTolerance
lf_entity_get_tolerance(
	LfEntity     *self,
	LfResistance  resistance
);

/**
 * lf_entity_get_team:
 * @self: an #LfEntity
 *
 * Returns: the team (the player is %LF_MOBILE_TEAM_PLAYER_ALLY)
 */
LfMobileTeam
lf_entity_get_team(LfEntity *self);

/**
 * lf_entity_set_team:
 * @self: an #LfEntity
 * @team: a team
 */
void
lf_entity_set_team(
	LfEntity     *self,
	LfMobileTeam  team
);

/**
 * lf_entity_get_gender:
 * @self: an #LfEntity
 *
 * Returns: the gender
 */
LfMobileGender
lf_entity_get_gender(LfEntity *self);

/**
 * lf_entity_get_items:
 * @self: an #LfEntity
 *
 * Returns: (transfer none): the inventory
 */
LfItemCollection *
lf_entity_get_items(LfEntity *self);

/**
 * lf_entity_get_equipment:
 * @self: an #LfEntity
 *
 * Returns: (transfer none): what the entity wears and wields
 */
LfEquipTable *
lf_entity_get_equipment(LfEntity *self);

/**
 * lf_entity_get_gold:
 * @self: an #LfEntity
 *
 * Returns: gold pieces carried
 */
gint
lf_entity_get_gold(LfEntity *self);

/**
 * lf_entity_set_gold:
 * @self: an #LfEntity
 * @gold: gold pieces, at least 0
 */
void
lf_entity_set_gold(
	LfEntity *self,
	gint      gold
);

/**
 * lf_entity_get_position:
 * @self: an #LfEntity
 * @out_feet: (out caller-allocates) (array fixed-size=3): engine feet
 *   position
 */
void
lf_entity_get_position(
	LfEntity *self,
	gfloat   *out_feet
);

/**
 * lf_entity_set_position:
 * @self: an #LfEntity
 * @feet: (array fixed-size=3): engine feet position
 *
 * For the player the session copies the motor's feet here every tick;
 * enemies are moved by their #LfEnemyAi.
 */
void
lf_entity_set_position(
	LfEntity     *self,
	const gfloat *feet
);

/**
 * lf_entity_get_yaw:
 * @self: an #LfEntity
 *
 * Returns: heading in degrees (#LfCameraRig convention)
 */
gfloat
lf_entity_get_yaw(LfEntity *self);

/**
 * lf_entity_set_yaw:
 * @self: an #LfEntity
 * @yaw: heading in degrees
 */
void
lf_entity_set_yaw(
	LfEntity *self,
	gfloat    yaw
);

/**
 * lf_entity_get_load_id:
 * @self: an #LfEntity
 *
 * Returns: the stable save id: the spawn's #LfSceneSpawn load id for
 *   placed enemies, %LF_ENTITY_PLAYER_LOAD_ID for the player, a counter
 *   above %LF_ENTITY_DYNAMIC_LOAD_ID_BASE for spawned ones
 */
guint64
lf_entity_get_load_id(LfEntity *self);

/**
 * lf_entity_set_load_id:
 * @self: an #LfEntity
 * @load_id: the save id
 */
void
lf_entity_set_load_id(
	LfEntity *self,
	guint64   load_id
);

/**
 * LF_ENTITY_PLAYER_LOAD_ID:
 *
 * Load id of the player entity.
 */
#define LF_ENTITY_PLAYER_LOAD_ID (G_GUINT64_CONSTANT(1))

/**
 * LF_ENTITY_DYNAMIC_LOAD_ID_BASE:
 *
 * Entities spawned at run time (scripts, random encounters) get load ids
 * above this; placed entities use FNV-1a ids, which may collide with it
 * only with negligible probability.
 */
#define LF_ENTITY_DYNAMIC_LOAD_ID_BASE (G_GUINT64_CONSTANT(0xFFFF000000000000))

/**
 * lf_entity_set_hook_bus:
 * @self: an #LfEntity
 * @hooks: (nullable): the bus damage and death hooks go to; %NULL in
 *   unit tests (signals still fire)
 */
void
lf_entity_set_hook_bus(
	LfEntity  *self,
	LfHookBus *hooks
);

/**
 * lf_entity_damage:
 * @self: an #LfEntity
 * @amount: damage before hooks (negative heals are refused: 0 applied)
 * @source: where it comes from
 * @attacker: (nullable): who dealt it
 *
 * Emits %LF_HOOK_DAMAGE (transform) with fields "amount" (int),
 * "source" (nick), "target-load-id", "target-kind", "attacker-load-id"
 * (when there is one) and the target as subject; reads "amount" back
 * (clamped to 0 ..), applies it, fires #LfEntity::damaged, and kills the
 * entity at 0 health.  A dead entity takes no damage, except spell
 * damage on its corpse health (lf_entity_set_corpse_health()).  `debug.god-mode`
 * makes the player's hits apply 0 (#LfPlayer).
 *
 * Returns: the damage applied
 */
gint
lf_entity_damage(
	LfEntity       *self,
	gint            amount,
	LfDamageSource  source,
	LfEntity       *attacker
);

/**
 * lf_entity_die:
 * @self: an #LfEntity
 * @killer: (nullable): who killed it
 *
 * Health 0, the die vfunc, #LfEntity::died, then %LF_HOOK_ENTITY_DIED
 * ("load-id", "kind", "name", "mobile-id" for enemies, "killer-load-id",
 * "x", "y", "z"; subject: the entity).  Does nothing when already dead.
 */
void
lf_entity_die(
	LfEntity *self,
	LfEntity *killer
);

/**
 * lf_entity_is_dead:
 * @self: an #LfEntity
 *
 * Returns: %TRUE after lf_entity_die()
 */
gboolean
lf_entity_is_dead(LfEntity *self);

/**
 * lf_entity_save_state:
 * @self: an #LfEntity
 *
 * Everything needed to restore the entity: an `a{sv}` dictionary with
 * at least "kind", "name", "level", "attributes" (`ai`), "skills"
 * (`ai`), "health", "max-health", "fatigue", "max-fatigue", "magicka",
 * "max-magicka", "armor" (`ai`), "team", "gold", "position" (`ad`),
 * "yaw", "load-id", "dead", "items" (lf_item_collection_save_state()),
 * "equipment" (lf_equip_table_save_state()), "spellbook"
 * (lf_spellbook_save_state()), "effects" (lf_effect_manager_save_state()),
 * plus subclass fields.  The spellbook and the effects are optional when
 * restoring (saves before M5).  "dead" is true only for a corpse.
 * Health 0 with "dead" false is a killing blow that has not made the
 * corpse yet.
 *
 * Returns: (transfer full): a floating-free `a{sv}` #GVariant
 */
GVariant *
lf_entity_save_state(LfEntity *self);

/**
 * lf_entity_restore_state:
 * @self: an #LfEntity
 * @state: a dictionary from lf_entity_save_state()
 * @templates: (nullable): item templates to rebuild the inventory with
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; %LF_ERROR_INVALID_DATA leaves @self unchanged
 */
gboolean
lf_entity_restore_state(
	LfEntity             *self,
	GVariant             *state,
	LfItemTemplateTable  *templates,
	GError              **error
);

/**
 * lf_entity_get_effects:
 * @self: an #LfEntity
 *
 * Returns: (transfer none): the entity's live magic (M5)
 */
LfEffectManager *
lf_entity_get_effects(LfEntity *self);

/**
 * lf_entity_get_spellbook:
 * @self: an #LfEntity
 *
 * Returns: (transfer none): the spells the entity knows (M5)
 */
LfSpellbook *
lf_entity_get_spellbook(LfEntity *self);

/**
 * lf_entity_get_hook_bus:
 * @self: an #LfEntity
 *
 * Returns: (transfer none) (nullable): the bus set with
 *   lf_entity_set_hook_bus()
 */
LfHookBus *
lf_entity_get_hook_bus(LfEntity *self);

/* --- M11 (U11.5): the respawn --- */

/**
 * lf_entity_revive:
 * @self: an #LfEntity
 * @health: the health it comes back with (clamped to 1 .. maximum)
 *
 * Brings a dead entity back (death.mode respawn, docs/combat/feel.org):
 * the dead flag clears and the health is set; nothing else changes.  A
 * living entity only has its health set.
 */
void
lf_entity_revive(
	LfEntity *self,
	gint      health
);

/**
 * lf_entity_set_corpse_health:
 * @self: an #LfEntity
 * @health: hit points of its body once dead (0: none)
 *
 * A dead entity whose body can still be struck (foes.expansion: a corpse
 * that gets back up, docs/entity/enemy-expansion.org): spells reach it
 * (lf_casting_candidates()) and lf_entity_damage() lowers this pool
 * with spell damage (%LF_DAMAGE_SOURCE_SPELL) instead of the health,
 * without the damage hooks; any other source does nothing, weapons
 * never strike the dead.  lf_entity_revive() clears it.
 */
void
lf_entity_set_corpse_health(
	LfEntity *self,
	gint      health
);

/**
 * lf_entity_get_corpse_health:
 * @self: an #LfEntity
 *
 * Returns: the hit points left to its dead body (0 while alive, or when
 *   its body cannot be struck)
 */
gint
lf_entity_get_corpse_health(LfEntity *self);

/**
 * lf_entity_set_max_magicka:
 * @self: an #LfEntity
 * @max_magicka: maximum spell points (0 or more); current magicka is
 *   clamped
 *
 * Sets the maximum outright, for an entity whose figures come from
 * elsewhere (M17 U17.3: a server body mirrors a realm character's spell
 * points).  A later change of intelligence or career derives it again.
 */
void
lf_entity_set_max_magicka(
	LfEntity *self,
	gint      max_magicka
);

/* --- M17 (U17.2): bodies the space records do not keep --- */

/**
 * lf_entity_set_saved:
 * @self: an #LfEntity
 * @saved: %FALSE keeps the entity out of #LfEntityManager's space
 *   records (and so out of the "entities" save section)
 *
 * Bot companions (docs/bots/bots.org) follow the player from space to
 * space and are saved by their own section; the manager drops them with
 * the space they were in and never brings them back from its records.
 * Entities are saved by default.
 */
void
lf_entity_set_saved(
	LfEntity *self,
	gboolean  saved
);

/**
 * lf_entity_get_saved:
 * @self: an #LfEntity
 *
 * Returns: %FALSE for an entity lf_entity_set_saved() keeps out of the
 *   space records
 */
gboolean
lf_entity_get_saved(LfEntity *self);

G_END_DECLS

#endif /* LF_ENTITY_H */
