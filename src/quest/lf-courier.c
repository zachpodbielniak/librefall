/*
 * lf-courier.c - a press pass, four jobs, seven side jobs, and a sheet
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M23 (U23.5). Re-derived. The printer is in one city. The sheet's
 * sentences are ours and name a raid, a rank or a voyage only when the
 * living world already has one. No imported issue is shipped.
 */

#include "librefall.h"

#include "items/lf-items-private.h"

#include <string.h>

#define COURIER_DATA_KEY "lf-courier"
#define COURIER_OWNER    "lf-courier"
#define COURIER_TABLE    "courier"
#define PASS_WEIGHT      (0.1)

typedef struct {
	const gchar *id;
	const gchar *title;
	const gchar *line;
} CourierJob;

static const CourierJob MAINS[LF_COURIER_MAIN_COUNT] = {
	{ "firstsheet", "A First Sheet", "Print the first sheet and leave it at the stall." },
	{ "secondrun", "A Second Run", "Carry the second sheet across the city." },
	{ "thirdnotice", "A Third Notice", "Post the third notice where the crowd can read it." },
	{ "lastedition", "A Last Edition", "Close the week with the last edition." }
};

static const CourierJob SIDES[LF_COURIER_SIDE_COUNT] = {
	{ "docknote", "A Dock Note", "Write down what the dock saw this morning." },
	{ "guildwhisper", "A Guild Whisper", "Ask one hall what it will admit in print." },
	{ "stormreport", "A Storm Report", "Note the weather the city actually had." },
	{ "marketcount", "A Market Count", "Count the stalls that opened today." },
	{ "nightwatch", "A Night Watch", "Record who walked the square after dark." },
	{ "lostletter", "A Lost Letter", "Find a letter the stall dropped and file it." },
	{ "quietrumour", "A Quiet Rumour", "Print one rumour only if two people tell it." }
};

struct _LfCourier {
	GObject              parent_instance;

	LfSession           *session; /* weak */
	LfHookBus           *hooks;   /* owned, nullable */
	gchar               *owner;   /* hook owner; freed in finalize */
	gchar               *here;    /* location-enter name; freed in finalize */
	gint                 next_main;
	LfItemTemplateTable *table;   /* owned, nullable, the priced pass */
	LfItemTemplateTable *shelf;   /* owned, nullable, the price-0 token */
};

G_DEFINE_FINAL_TYPE(LfCourier, lf_courier, G_TYPE_OBJECT)

static gboolean
option_on(LfCourier *self)
{
	gboolean on;

	if (self->session == NULL || lf_session_get_config(self->session) == NULL)
		return FALSE;
	on = FALSE;
	g_object_get(lf_session_get_config(self->session), "quests-courier", &on, NULL);
	return on;
}

static gchar *
table_text(
	const gchar *path,
	const gchar *fallback
){
	gchar *text;

	text = lf_tables_lookup_string(lf_tables_get_default(), COURIER_TABLE, path);
	if (text == NULL || text[0] == '\0') {
		g_free(text);
		return g_strdup(fallback);
	}
	return text;
}

static const gchar *
player_city(LfSession *session)
{
	LfWorld *world;
	LfLocation *location;
	LfOverworld *overworld;

	if (session == NULL)
		return NULL;
	world = lf_session_get_world(session);
	if (world == NULL)
		return NULL;
	if (lf_world_get_space(world) == LF_SPACE_EXTERIOR) {
		overworld = lf_world_get_overworld(world);
		location = overworld != NULL ? lf_overworld_get_current_location(overworld) : NULL;
	} else {
		location = lf_world_get_location(world);
	}
	if (location == NULL)
		return NULL;
	return lf_location_get_name(location);
}

static gboolean
is_printer_city(const gchar *city)
{
	return city != NULL && g_ascii_strcasecmp(city, LF_COURIER_CITY) == 0;
}

static LfItemTemplateTable *
pass_table(
	gint     price,
	gdouble  weight,
	GError **error
){
	LfItemTemplate tmpl;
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

	memset(&tmpl, 0, sizeof(tmpl));
	tmpl.index = 0;
	tmpl.name = (gchar *)LF_COURIER_PASS_NAME;
	tmpl.base_price = price;
	tmpl.base_weight = weight;
	tmpl.hit_points = 1;
	g_variant_builder_init(&list, G_VARIANT_TYPE("av"));
	g_variant_builder_add(&list, "v", g_variant_new_int64(0));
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
	return lf_item_template_table_new_from_data(NULL, &tmpl, 1, data, error);
}

static gboolean
ensure_table(
	LfCourier *self,
	GError   **error
){
	g_autoptr(GError) local = NULL;

	if (self->table != NULL)
		return TRUE;
	self->table = pass_table(LF_COURIER_PASS_PRICE, PASS_WEIGHT, &local);
	if (self->table == NULL) {
		g_debug("courier: pass template was not built (%s)",
		        local != NULL ? local->message : "no table");
		g_propagate_error(error, g_steal_pointer(&local));
		return FALSE;
	}
	return TRUE;
}

static guint64
start_job(
	LfCourier       *self,
	const CourierJob *job,
	const gchar      *key_prefix,
	gint              index,
	GError          **error
){
	g_autoptr(LfQuest) quest = NULL;
	g_autofree gchar *title_path = NULL;
	g_autofree gchar *line_path = NULL;
	g_autofree gchar *title = NULL;
	g_autofree gchar *line = NULL;
	const gchar *lines[2];
	LfQuestMachine *machine;

	machine = self->session != NULL ? lf_session_get_quest_machine(self->session) : NULL;
	if (machine == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "courier: there is no quest machine");
		return 0;
	}
	title_path = g_strdup_printf("%s/%d/title", key_prefix, index);
	line_path = g_strdup_printf("%s/%d/line", key_prefix, index);
	title = table_text(title_path, job->title);
	line = table_text(line_path, job->line);
	lines[0] = line;
	lines[1] = NULL;
	quest = lf_quest_new(job->id, LF_QUEST_SOURCE_BUILDER);
	lf_quest_set_display_name(quest, title);
	lf_quest_add_message(quest, LF_QUEST_MSG_ID_QUEST_LOG_ENTRY, lines);
	if (lf_quest_add_task(quest, "startup", LF_QUEST_TASK_HEADLESS, -1, error) < 0)
		return 0;
	return lf_quest_machine_start_quest(machine, quest, error);
}

static void
remember_place(
	LfCourier   *self,
	const gchar *name
){
	g_free(self->here);
	self->here = g_strdup(name);
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	/* new-game carries the start's name and runs after location-enter.
	 * next_main is a printer's progress and is not cleared. */
	remember_place(LF_COURIER(user_data), lf_hook_event_get_string(event, "location-name"));
	return FALSE;
}

static gboolean
on_location_enter(
	LfHookEvent *event,
	gpointer     user_data
){
	remember_place(LF_COURIER(user_data), lf_hook_event_get_string(event, "location-name"));
	return FALSE;
}

static gboolean
on_location_exit(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	remember_place(LF_COURIER(user_data), NULL);
	return FALSE;
}

static void
lf_courier_dispose(GObject *object)
{
	LfCourier *self;

	self = LF_COURIER(object);
	if (self->hooks != NULL && self->owner != NULL)
		lf_hook_bus_disconnect_owner(self->hooks, self->owner);
	g_clear_object(&self->hooks);
	g_clear_object(&self->table);
	g_clear_object(&self->shelf);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	G_OBJECT_CLASS(lf_courier_parent_class)->dispose(object);
}

static void
lf_courier_finalize(GObject *object)
{
	LfCourier *self;

	self = LF_COURIER(object);
	g_free(self->owner);
	g_free(self->here);
	G_OBJECT_CLASS(lf_courier_parent_class)->finalize(object);
}

static void
lf_courier_class_init(LfCourierClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_courier_dispose;
	object_class->finalize = lf_courier_finalize;
}

static void
lf_courier_init(LfCourier *self)
{
	(void)self;
}

LfCourier *
lf_courier_attach(LfSession *session)
{
	LfCourier *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_courier_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfCourier *)g_object_new(LF_TYPE_COURIER, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), COURIER_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->owner = g_strdup_printf("%s:%p", COURIER_OWNER, (gpointer)self);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_NEW_GAME, self->owner,
		                         on_new_game, self, NULL, 0);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOCATION_ENTER, self->owner,
		                         on_location_enter, self, NULL, 0);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOCATION_EXIT, self->owner,
		                         on_location_exit, self, NULL, 0);
	}
	return self;
}

LfCourier *
lf_courier_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return (LfCourier *)g_object_get_data(G_OBJECT(session), COURIER_DATA_KEY);
}

gboolean
lf_courier_sell_pass(
	LfCourier    *self,
	const gchar  *city,
	GError      **error
){
	g_autoptr(LfItem) pass = NULL;
	LfEntity *player;
	LfItemCollection *items;

	g_return_val_if_fail(LF_IS_COURIER(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!option_on(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "courier: the printer is shut");
		return FALSE;
	}
	if (!is_printer_city(city)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "courier: this city has no printer");
		return FALSE;
	}
	player = self->session != NULL ? LF_ENTITY(lf_session_get_player(self->session)) : NULL;
	items = player != NULL ? lf_entity_get_items(player) : NULL;
	if (player == NULL || items == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "courier: there is no player");
		return FALSE;
	}
	if (lf_entity_get_gold(player) < LF_COURIER_PASS_PRICE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "courier: you cannot afford the pass");
		return FALSE;
	}
	if (!ensure_table(self, error))
		return FALSE;
	pass = lf_item_new(self->table, LF_ITEM_GROUP_MISC_ITEMS, 0, error);
	if (pass == NULL)
		return FALSE;
	lf_entity_set_gold(player, lf_entity_get_gold(player) - LF_COURIER_PASS_PRICE);
	lf_item_collection_add(items, pass);
	return TRUE;
}

gboolean
lf_courier_buy(
	LfCourier  *self,
	GError    **error
){
	const gchar *city;

	g_return_val_if_fail(LF_IS_COURIER(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!option_on(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "courier: the printer is shut");
		return FALSE;
	}
	city = lf_courier_get_place(self);
	if (!is_printer_city(city)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "courier: this city has no printer");
		return FALSE;
	}
	return lf_courier_sell_pass(self, city, error);
}

guint64
lf_courier_start_main(
	LfCourier  *self,
	gint        beat,
	GError    **error
){
	guint64 uid;

	g_return_val_if_fail(LF_IS_COURIER(self), 0);
	g_return_val_if_fail(error == NULL || *error == NULL, 0);

	if (!option_on(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "courier: the printer is shut");
		return 0;
	}
	if (beat != self->next_main || beat < 0 || beat >= LF_COURIER_MAIN_COUNT) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "courier: that sheet is not the next one");
		return 0;
	}
	uid = start_job(self, &MAINS[beat], "mains", beat, error);
	if (uid != 0)
		self->next_main++;
	return uid;
}

guint64
lf_courier_start_side(
	LfCourier  *self,
	gint        index,
	GError    **error
){
	g_return_val_if_fail(LF_IS_COURIER(self), 0);
	g_return_val_if_fail(error == NULL || *error == NULL, 0);

	if (!option_on(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "courier: the printer is shut");
		return 0;
	}
	if (index < 0 || index >= LF_COURIER_SIDE_COUNT) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "courier: there is no such note");
		return 0;
	}
	if (self->session != NULL && lf_session_get_quest_machine(self->session) != NULL &&
	    lf_quest_machine_find_quest(lf_session_get_quest_machine(self->session),
	                                SIDES[index].id) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "courier: that note is already out");
		return 0;
	}
	return start_job(self, &SIDES[index], "sides", index, error);
}

gint
lf_courier_side_count(void)
{
	return LF_COURIER_SIDE_COUNT;
}

static void
append_sentence(
	GString     *text,
	const gchar *path,
	const gchar *fallback
){
	g_autofree gchar *line = NULL;

	line = table_text(path, fallback);
	g_string_append(text, line);
	g_string_append_c(text, '\n');
}

gchar *
lf_courier_compose_issue(LfCourier *self)
{
	g_autoptr(GString) text = NULL;
	g_autofree gchar *paper = NULL;
	g_autofree gchar *tail = NULL;
	LfFarmRaids *raids;
	LfGuildManager *guilds;
	LfAirship *airship;
	LfFarmVisitKind kind;
	const gchar *raid_path;
	const gchar *raid_fallback;
	gint rank;
	gboolean singer;
	LfGuildKind gkind;

	g_return_val_if_fail(LF_IS_COURIER(self), NULL);

	if (!option_on(self))
		return NULL;
	text = g_string_new("");
	paper = table_text("paper", "The City Sheet");
	g_string_append(text, paper);
	g_string_append_c(text, '\n');

	kind = LF_FARM_VISIT_NONE;
	raids = self->session != NULL ? lf_farm_raids_get_for_session(self->session) : NULL;
	if (raids != NULL)
		kind = lf_farm_raids_get_last_kind(raids);
	switch (kind) {
	case LF_FARM_VISIT_BANDITS:
		raid_path = "issue/bandits";
		raid_fallback = "The sheet says bandits were on the farm road.";
		break;
	case LF_FARM_VISIT_ORCS:
		raid_path = "issue/orcs";
		raid_fallback = "The sheet says orcs were on the farm road.";
		break;
	case LF_FARM_VISIT_GIANT:
		raid_path = "issue/giant";
		raid_fallback = "The sheet says a giant was on the farm road.";
		break;
	case LF_FARM_VISIT_RECRUIT:
		raid_path = "issue/recruit";
		raid_fallback = "The sheet says a quiet meeting was on the farm road.";
		break;
	case LF_FARM_VISIT_NONE:
	default:
		raid_path = "issue/none";
		raid_fallback = "The sheet says no raid was seen.";
		break;
	}
	append_sentence(text, raid_path, raid_fallback);

	rank = -1;
	singer = FALSE;
	guilds = self->session != NULL ? lf_session_get_guilds(self->session) : NULL;
	if (guilds != NULL && lf_guild_manager_get_bards_rank(guilds) >= 0) {
		rank = lf_guild_manager_get_bards_rank(guilds);
		singer = TRUE;
	} else if (guilds != NULL) {
		for (gkind = (LfGuildKind)1; gkind <= LF_GUILD_KIND_WITCHES_COVEN; gkind++) {
			LfGuild *guild;

			guild = lf_guild_manager_get_membership(guilds, gkind);
			if (guild == NULL)
				continue;
			rank = lf_guild_get_rank(guild);
			break;
		}
	}
	if (singer) {
		g_autofree gchar *stem = NULL;

		stem = table_text("issue/singer", "The sheet names a singer of rank ");
		tail = g_strdup_printf("%s%d.\n", stem, rank);
		g_string_append(text, tail);
		g_clear_pointer(&tail, g_free);
	} else if (rank >= 0) {
		g_autofree gchar *stem = NULL;

		stem = table_text("issue/guild", "The sheet names a guild rank of ");
		tail = g_strdup_printf("%s%d.\n", stem, rank);
		g_string_append(text, tail);
		g_clear_pointer(&tail, g_free);
	} else {
		append_sentence(text, "issue/norank", "The sheet names no guild rank.");
	}

	airship = self->session != NULL ? lf_airship_get_for_session(self->session) : NULL;
	if (airship != NULL && lf_airship_get_in_transit(airship) &&
	    lf_airship_get_city(airship) != NULL) {
		g_autofree gchar *stem = NULL;

		stem = table_text("issue/voyage", "The sheet notes a voyage toward ");
		tail = g_strdup_printf("%s%s.\n", stem, lf_airship_get_city(airship));
		g_string_append(text, tail);
	} else {
		append_sentence(text, "issue/novoyage", "The sheet notes no voyage.");
	}
	return g_string_free(g_steal_pointer(&text), FALSE);
}

const gchar *
lf_courier_get_place(LfCourier *self)
{
	g_return_val_if_fail(LF_IS_COURIER(self), NULL);

	if (self->here != NULL && self->here[0] != '\0')
		return self->here;
	return player_city(self->session);
}

static gboolean
is_shelf_token(LfItem *item)
{
	g_autofree gchar *name = NULL;

	if (item == NULL)
		return FALSE;
	name = lf_item_get_name(item);
	/* the real pass is the same name at the real price; only the token is free */
	return g_strcmp0(name, LF_COURIER_PASS_NAME) == 0 && lf_item_get_value(item) == 0;
}

static void
drop_shelf_tokens(LfItemCollection *stock)
{
	guint i;

	i = lf_item_collection_get_count(stock);
	while (i > 0) {
		LfItem *item;

		i--;
		item = lf_item_collection_get_item(stock, i);
		if (is_shelf_token(item))
			lf_item_collection_remove(stock, item);
	}
}

static gboolean
ensure_shelf(
	LfCourier *self,
	GError   **error
){
	g_autoptr(GError) local = NULL;

	if (self->shelf != NULL)
		return TRUE;
	self->shelf = pass_table(0, 0.0, &local);
	if (self->shelf == NULL) {
		g_debug("courier: shelf token was not built (%s)",
		        local != NULL ? local->message : "no table");
		g_propagate_error(error, g_steal_pointer(&local));
		return FALSE;
	}
	return TRUE;
}

void
lf_courier_add_to_stock(
	LfSession        *session,
	LfItemCollection *stock,
	gint              building_type
){
	LfCourier *self;
	g_autoptr(LfItem) item = NULL;
	g_autoptr(GError) error = NULL;

	g_return_if_fail(stock == NULL || LF_IS_ITEM_COLLECTION(stock));

	if (session == NULL || stock == NULL || building_type != (gint)LF_BUILDING_TYPE_BOOKSELLER)
		return;
	self = lf_courier_get_for_session(session);
	if (self == NULL || !option_on(self))
		return;
	/* a purchase the same day puts the token back; a wrong city takes it off */
	drop_shelf_tokens(stock);
	if (!is_printer_city(lf_courier_get_place(self)))
		return;
	if (!ensure_shelf(self, &error))
		return;
	item = lf_item_new(self->shelf, LF_ITEM_GROUP_MISC_ITEMS, 0, &error);
	if (item == NULL) {
		g_debug("courier: the pass was not stocked (%s)",
		        error != NULL ? error->message : "no item");
		return;
	}
	lf_item_collection_add(stock, item);
}

gint
lf_courier_fulfill_purchase(
	LfSession         *session,
	LfItemCollection  *stock,
	GPtrArray         *items,
	GError           **error
){
	LfCourier *self;
	LfItem *token;
	guint i;
	gboolean saw;

	g_return_val_if_fail(LF_IS_SESSION(session), -1);
	g_return_val_if_fail(LF_IS_ITEM_COLLECTION(stock), -1);
	g_return_val_if_fail(items != NULL, -1);
	g_return_val_if_fail(error == NULL || *error == NULL, -1);

	self = lf_courier_get_for_session(session);
	if (self == NULL || items->len == 0)
		return -1;
	saw = FALSE;
	token = NULL;
	for (i = 0; i < items->len; i++) {
		LfItem *item;

		item = LF_ITEM(g_ptr_array_index(items, i));
		if (!is_shelf_token(item))
			continue;
		if (saw || items->len != 1) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Buy that on its own.");
			return 0;
		}
		saw = TRUE;
		token = item;
	}
	if (!saw)
		return -1;
	if (!lf_courier_sell_pass(self, lf_courier_get_place(self), error))
		return 0;
	lf_item_collection_remove(stock, token);
	lf_courier_add_to_stock(session, stock, (gint)LF_BUILDING_TYPE_BOOKSELLER);
	return 1;
}
