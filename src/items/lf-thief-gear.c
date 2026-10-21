/*
 * lf-thief-gear.c - five tools a fence sells when the thief rules are on
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M23 (U23.5). Re-derived. No mod item, number or text.
 *
 * The tools are a private item table, the same shape as a piece of chalk,
 * so a session with no FALL.EXE templates can still stock them. They are
 * miscellaneous, so the equip table will not take them: lf_thief_gear_wear()
 * is the worn bit the formulas read. The session pointer is stored on the
 * player because enemy AI and a container take have no session of their own.
 * Missing that pointer, or the option off, is the classic formula and draws
 * no extra random number.
 */

#include "librefall.h"

#include "items/lf-items-private.h"

#include <string.h>

#define GEAR_DATA_KEY "lf-thief-gear"
#define GEAR_OWNER    "thief-gear"
#define SESSION_KEY   "lf-thief-session"
#define WORN_KEY      "lf-thief-worn"

static const gchar *const GEAR_NAMES[LF_THIEF_GEAR_COUNT] = {
	"Lockpicks",
	"Guild Mark",
	"Bracelet",
	"Hook and Rope",
	"Pebbles"
};

static const gint GEAR_PRICES[LF_THIEF_GEAR_COUNT] = { 25, 80, 40, 60, 5 };

static const gdouble GEAR_WEIGHTS[LF_THIEF_GEAR_COUNT] = { 0.2, 0.1, 0.1, 0.5, 0.2 };

static const gchar *const BONUS_PATHS[LF_THIEF_GEAR_COUNT] = {
	"gear/lockpicks",
	"gear/guild-mark",
	"gear/bracelet",
	"gear/hook-and-rope",
	"gear/pebbles"
};

static const gint BONUS_FALLBACK[LF_THIEF_GEAR_COUNT] = { 15, 10, 8, 12, 6 };

struct _LfThiefGear {
	GObject    parent_instance;

	LfSession *session; /* weak */
	LfHookBus *hooks;   /* owned, nullable */
	gchar     *owner;
};

G_DEFINE_FINAL_TYPE(LfThiefGear, lf_thief_gear, G_TYPE_OBJECT)

static gint
gear_bonus(LfThiefGearKind kind)
{
	gint64 value;

	if (kind < 0 || kind >= LF_THIEF_GEAR_COUNT)
		return 0;
	if (!lf_tables_lookup_int(lf_tables_get_default(), "skulduggery", BONUS_PATHS[kind], &value))
		return BONUS_FALLBACK[kind];
	return (gint)value;
}

static LfItemTemplateTable *
gear_table(GError **error)
{
	LfItemTemplate tmpls[LF_THIEF_GEAR_COUNT];
	GVariantBuilder root;
	GVariantBuilder groups;
	GVariantBuilder entry;
	GVariantBuilder list;
	GVariantBuilder materials;
	GVariantBuilder textures;
	GVariantBuilder column;
	g_autoptr(GVariant) data = NULL;
	guint i;
	guint n;
	const gchar *columns[] = { "weight", "value", "condition", "plate-armor" };

	memset(tmpls, 0, sizeof(tmpls));
	g_variant_builder_init(&list, G_VARIANT_TYPE("av"));
	for (i = 0; i < LF_THIEF_GEAR_COUNT; i++) {
		tmpls[i].index = (gint)i;
		tmpls[i].name = (gchar *)GEAR_NAMES[i];
		tmpls[i].base_price = GEAR_PRICES[i];
		tmpls[i].base_weight = GEAR_WEIGHTS[i];
		tmpls[i].hit_points = 1;
		g_variant_builder_add(&list, "v", g_variant_new_int64((gint64)i));
	}
	g_variant_builder_init(&entry, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&entry, "{sv}", "group", g_variant_new_string("misc-items"));
	g_variant_builder_add(&entry, "{sv}", "templates", g_variant_builder_end(&list));
	g_variant_builder_init(&groups, G_VARIANT_TYPE("av"));
	g_variant_builder_add(&groups, "v", g_variant_builder_end(&entry));

	g_variant_builder_init(&materials, G_VARIANT_TYPE_VARDICT);
	for (i = 0; i < G_N_ELEMENTS(columns); i++) {
		g_variant_builder_init(&column, G_VARIANT_TYPE("av"));
		for (n = 0; n < LF_ITEM_MATERIAL_COUNT; n++)
			g_variant_builder_add(&column, "v", g_variant_new_int64(0));
		g_variant_builder_add(&materials, "{sv}", columns[i], g_variant_builder_end(&column));
	}
	g_variant_builder_add(&materials, "{sv}", "leather-armor", g_variant_new_int64(0));
	g_variant_builder_add(&materials, "{sv}", "chain-armor", g_variant_new_int64(0));

	g_variant_builder_init(&textures, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&textures, "{sv}", "armor-archive-female", g_variant_new_int64(0));
	g_variant_builder_add(&textures, "{sv}", "armor-archive-male", g_variant_new_int64(0));

	g_variant_builder_init(&root, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&root, "{sv}", "groups", g_variant_builder_end(&groups));
	g_variant_builder_add(&root, "{sv}", "materials", g_variant_builder_end(&materials));
	g_variant_builder_add(&root, "{sv}", "textures", g_variant_builder_end(&textures));
	data = g_variant_ref_sink(g_variant_builder_end(&root));
	return lf_item_template_table_new_from_data(NULL, tmpls, LF_THIEF_GEAR_COUNT, data, error);
}

static void
bind_player(LfThiefGear *self)
{
	LfPlayer *player;

	if (self->session == NULL)
		return;
	player = lf_session_get_player(self->session);
	if (player == NULL)
		return;
	g_object_set_data(G_OBJECT(player), SESSION_KEY, self->session);
}

static gboolean
on_bind(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	bind_player(LF_THIEF_GEAR(user_data));
	return FALSE;
}

static void
lf_thief_gear_dispose(GObject *object)
{
	LfThiefGear *self;
	LfPlayer *player;

	self = LF_THIEF_GEAR(object);
	if (self->session != NULL) {
		player = lf_session_get_player(self->session);
		if (player != NULL)
			g_object_set_data(G_OBJECT(player), SESSION_KEY, NULL);
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	if (self->hooks != NULL && self->owner != NULL)
		lf_hook_bus_disconnect_owner(self->hooks, self->owner);
	g_clear_object(&self->hooks);
	G_OBJECT_CLASS(lf_thief_gear_parent_class)->dispose(object);
}

static void
lf_thief_gear_finalize(GObject *object)
{
	LfThiefGear *self;

	self = LF_THIEF_GEAR(object);
	g_free(self->owner);
	G_OBJECT_CLASS(lf_thief_gear_parent_class)->finalize(object);
}

static void
lf_thief_gear_class_init(LfThiefGearClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_thief_gear_dispose;
	object_class->finalize = lf_thief_gear_finalize;
}

static void
lf_thief_gear_init(LfThiefGear *self)
{
	(void)self;
}

LfThiefGear *
lf_thief_gear_attach(LfSession *session)
{
	LfThiefGear *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_thief_gear_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfThiefGear *)g_object_new(LF_TYPE_THIEF_GEAR, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), GEAR_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->owner = g_strdup_printf("%s:%p", GEAR_OWNER, (gpointer)self);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_PRE_UPDATE, self->owner,
		                         on_bind, self, NULL, 0);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_NEW_GAME, self->owner,
		                         on_bind, self, NULL, 0);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOAD, self->owner,
		                         on_bind, self, NULL, 0);
	}
	bind_player(self);
	return self;
}

LfThiefGear *
lf_thief_gear_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return (LfThiefGear *)g_object_get_data(G_OBJECT(session), GEAR_DATA_KEY);
}

gboolean
lf_thief_gear_option_on(LfSession *session)
{
	gboolean on;

	if (session == NULL || lf_session_get_config(session) == NULL)
		return FALSE;
	on = FALSE;
	g_object_get(lf_session_get_config(session), "rules-skulduggery", &on, NULL);
	return on;
}

gboolean
lf_thief_gear_trains_while_sneaking(LfSession *session)
{
	return lf_thief_gear_option_on(session);
}

gboolean
lf_thief_gear_should_train_stealth(
	LfSession *session,
	gboolean   sneaking,
	gboolean   enemy_near
){
	if (!sneaking)
		return FALSE;
	if (lf_thief_gear_trains_while_sneaking(session))
		return TRUE;
	return enemy_near;
}

static guint
worn_mask(LfEntity *player)
{
	if (player == NULL)
		return 0;
	return GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(player), WORN_KEY));
}

void
lf_thief_gear_fill_context(
	LfSession           *session,
	LfEntity            *player,
	LfCrimeSkillContext *ctx
){
	LfPlayerMotor *motor;
	LfEquipTable *equip;
	guint mask;
	gint part;

	g_return_if_fail(ctx != NULL);

	memset(ctx, 0, sizeof(*ctx));
	ctx->on = lf_thief_gear_option_on(session);
	if (player == NULL)
		return;
	ctx->agility = lf_entity_get_attribute(player, LF_ATTRIBUTE_AGILITY);
	ctx->intelligence = lf_entity_get_attribute(player, LF_ATTRIBUTE_INTELLIGENCE);
	ctx->luck = lf_entity_get_attribute(player, LF_ATTRIBUTE_LUCK);
	ctx->speed = lf_entity_get_attribute(player, LF_ATTRIBUTE_SPEED);
	ctx->personality = lf_entity_get_attribute(player, LF_ATTRIBUTE_PERSONALITY);
	if (lf_entity_get_skill(player, LF_SKILL_STEALTH) >= 100)
		ctx->mastered = TRUE;
	motor = session != NULL ? lf_session_get_player_motor(session) : NULL;
	if (motor != NULL && lf_player_motor_get_state(motor) == LF_MOTOR_STATE_CROUCH)
		ctx->crouched = TRUE;
	equip = lf_entity_get_equipment(player);
	if (equip != NULL) {
		for (part = 0; part < LF_BODY_PART_COUNT; part++) {
			if (lf_equip_table_get_item_for_body_part(equip, (LfBodyPart)part) != NULL)
				ctx->armor_pieces++;
		}
	}
	mask = worn_mask(player);
	if (mask & (1u << LF_THIEF_GEAR_LOCKPICKS))
		ctx->lockpick_bonus += gear_bonus(LF_THIEF_GEAR_LOCKPICKS);
	if (mask & (1u << LF_THIEF_GEAR_GUILD_MARK))
		ctx->pickpocket_bonus += gear_bonus(LF_THIEF_GEAR_GUILD_MARK);
	if (mask & (1u << LF_THIEF_GEAR_BRACELET))
		ctx->pickpocket_bonus += gear_bonus(LF_THIEF_GEAR_BRACELET);
	if (mask & (1u << LF_THIEF_GEAR_HOOK_AND_ROPE))
		ctx->stealth_bonus += gear_bonus(LF_THIEF_GEAR_HOOK_AND_ROPE);
	if (mask & (1u << LF_THIEF_GEAR_PEBBLES))
		ctx->stealth_bonus += gear_bonus(LF_THIEF_GEAR_PEBBLES);
}

gint
lf_thief_gear_stealth_chance(
	LfEntity *entity,
	gint      distance_df,
	gint      skill
){
	LfSession *session;
	LfCrimeSkillContext ctx;

	if (entity == NULL)
		return lf_crime_stealth_chance(distance_df, skill);
	session = (LfSession *)g_object_get_data(G_OBJECT(entity), SESSION_KEY);
	if (!LF_IS_SESSION(session))
		return lf_crime_stealth_chance(distance_df, skill);
	lf_thief_gear_fill_context(session, entity, &ctx);
	return lf_crime_stealth_resolved(distance_df, skill, &ctx);
}

gboolean
lf_thief_gear_container_allowed(
	LfEntity *player,
	LfItem   *item,
	gint      roll
){
	LfSession *session;
	LfRandom *random;
	LfCrimeSkillContext ctx;
	gint chance;

	if (player == NULL || item == NULL)
		return TRUE;
	session = (LfSession *)g_object_get_data(G_OBJECT(player), SESSION_KEY);
	if (!LF_IS_SESSION(session) || !lf_thief_gear_option_on(session))
		return TRUE;
	lf_thief_gear_fill_context(session, player, &ctx);
	ctx.item_weight = (gint)(lf_item_get_weight(item) + 0.5);
	chance = lf_crime_pickpocket_resolved(lf_entity_get_skill(player, LF_SKILL_PICKPOCKET), &ctx);
	if (roll == 0) {
		random = lf_session_get_random(session);
		if (random == NULL)
			return TRUE;
		return lf_random_success_roll(random, chance);
	}
	return roll <= chance;
}

const gchar *
lf_thief_gear_name(LfThiefGearKind kind)
{
	if (kind < 0 || kind >= LF_THIEF_GEAR_COUNT)
		return "";
	return GEAR_NAMES[kind];
}

gint
lf_thief_gear_price(LfThiefGearKind kind)
{
	if (kind < 0 || kind >= LF_THIEF_GEAR_COUNT)
		return 0;
	return GEAR_PRICES[kind];
}

LfItem *
lf_thief_gear_make(
	LfThiefGearKind   kind,
	GError          **error
){
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(GError) local = NULL;

	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (kind < 0 || kind >= LF_THIEF_GEAR_COUNT) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "thief gear: unknown tool");
		return NULL;
	}
	table = gear_table(&local);
	if (table == NULL) {
		g_debug("thief gear: template was not built (%s)",
		        local != NULL ? local->message : "no table");
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}
	return lf_item_new(table, LF_ITEM_GROUP_MISC_ITEMS, (gint)kind, error);
}

gboolean
lf_thief_gear_wear(
	LfEntity *player,
	LfItem   *item
){
	g_autofree gchar *name = NULL;
	guint mask;
	gint kind;

	g_return_val_if_fail(LF_IS_ENTITY(player), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	name = lf_item_get_name(item);
	for (kind = 0; kind < LF_THIEF_GEAR_COUNT; kind++) {
		if (g_strcmp0(name, GEAR_NAMES[kind]) == 0) {
			mask = worn_mask(player);
			mask |= (1u << kind);
			g_object_set_data(G_OBJECT(player), WORN_KEY, GUINT_TO_POINTER(mask));
			return TRUE;
		}
	}
	return FALSE;
}
