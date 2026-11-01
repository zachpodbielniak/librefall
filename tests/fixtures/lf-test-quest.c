/*
 * lf-test-quest.c - a scripted quest world and invented quest data
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * See lf-test-quest.h.  Every name, number and sentence below is made
 * up for the tests.
 */

#include "lf-test-quest.h"

#include <glib/gstdio.h>
#include <string.h>

/* --- the fake world --- */

static void lf_tqm_world_iface_init(LfQuestWorldInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfTqmWorld, lf_tqm_world, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_QUEST_WORLD, lf_tqm_world_iface_init))

static void
lf_tqm_world_finalize(GObject *object)
{
	LfTqmWorld *self;

	self = LF_TQM_WORLD(object);
	g_hash_table_unref(self->reputation);
	g_hash_table_unref(self->held);
	g_hash_table_unref(self->names);
	g_ptr_array_unref(self->log);
	G_OBJECT_CLASS(lf_tqm_world_parent_class)->finalize(object);
}

static void
lf_tqm_world_class_init(LfTqmWorldClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_tqm_world_finalize;
}

static void
lf_tqm_world_init(LfTqmWorld *self)
{
	guint i;

	self->time = 10 * 86400 + 12 * 3600;
	self->level = 5;
	for (i = 0; i < LF_SKILL_COUNT; i++)
		self->skills[i] = 10;
	for (i = 0; i < 8; i++)
		self->attributes[i] = 40;
	self->gold = 100;
	self->reputation = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->names = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	for (i = 0; i < 4; i++)
		self->environment[i] = -1;
	self->in_town = TRUE;
	self->bind_places = TRUE;
	self->spawn_ok = TRUE;
	self->here_kind = LF_QUEST_SITE_NONE;
	self->here_x = -1;
	self->here_y = -1;
	self->at_type_p1 = -1;
	self->at_type_p2 = -1;
	self->held = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->log = g_ptr_array_new_with_free_func(g_free);
}

LfTqmWorld *
lf_tqm_world_new(void)
{
	return (LfTqmWorld *)g_object_new(LF_TYPE_TQM_WORLD, NULL);
}

static void
tqm_log(
	LfTqmWorld  *self,
	const gchar *format,
	...
) G_GNUC_PRINTF(2, 3);

static void
tqm_log(
	LfTqmWorld  *self,
	const gchar *format,
	...
){
	va_list args;
	gchar *line;

	va_start(args, format);
	line = g_strdup_vprintf(format, args);
	va_end(args);
	g_test_message("world: %s", line);
	g_ptr_array_add(self->log, line);
}

static gchar *
held_key(
	guint64 uid,
	guint   item
){
	return g_strdup_printf("%" G_GUINT64_FORMAT ":%u", uid, item);
}

void
lf_tqm_world_go_to_place(
	LfTqmWorld *self,
	guint       place
){
	self->here_kind = LF_QUEST_SITE_BUILDING;
	self->here_x = 100 + (gint)place;
	self->here_y = 200;
}

void
lf_tqm_world_go_nowhere(LfTqmWorld *self)
{
	self->here_kind = LF_QUEST_SITE_NONE;
	self->here_x = -1;
	self->here_y = -1;
}

void
lf_tqm_world_name(
	LfTqmWorld  *self,
	const gchar *symbol,
	const gchar *name
){
	g_hash_table_replace(self->names, g_strdup(symbol), g_strdup(name));
}

void
lf_tqm_world_set_held(
	LfTqmWorld *self,
	guint64     uid,
	guint       item,
	gboolean    held
){
	if (held)
		g_hash_table_add(self->held, held_key(uid, item));
	else {
		g_autofree gchar *key = NULL;

		key = held_key(uid, item);
		g_hash_table_remove(self->held, key);
	}
}

guint
lf_tqm_world_count(
	LfTqmWorld  *self,
	const gchar *prefix
){
	guint count;
	guint i;

	count = 0;
	for (i = 0; i < self->log->len; i++) {
		if (g_str_has_prefix((const gchar *)g_ptr_array_index(self->log, i), prefix))
			count++;
	}
	return count;
}

void
lf_tqm_world_assert_logged(
	LfTqmWorld  *self,
	const gchar *prefix
){
	guint i;

	if (lf_tqm_world_count(self, prefix) > 0)
		return;
	for (i = 0; i < self->log->len; i++)
		g_printerr("  log[%u] %s\n", i, (const gchar *)g_ptr_array_index(self->log, i));
	g_error("no world log entry starts with '%s'", prefix);
}

void
lf_tqm_world_clear_log(LfTqmWorld *self)
{
	g_ptr_array_set_size(self->log, 0);
}

static const gchar *
res_name(
	LfQuest *quest,
	gint     resource
){
	const LfQuestResource *r;

	if (resource < 0)
		return "-";
	r = lf_quest_get_resource(quest, (guint)resource);
	return r != NULL ? r->name : "?";
}

static guint64
w_get_time(LfQuestWorld *world)
{
	return LF_TQM_WORLD(world)->time;
}

static gint
w_get_player_level(LfQuestWorld *world)
{
	return LF_TQM_WORLD(world)->level;
}

static gint
w_get_player_skill(
	LfQuestWorld *world,
	gint          skill
){
	if (skill < 0 || skill >= LF_SKILL_COUNT)
		return 0;
	return LF_TQM_WORLD(world)->skills[skill];
}

static gint
w_get_player_attribute(
	LfQuestWorld *world,
	gint          attribute
){
	if (attribute < 0 || attribute >= 8)
		return 0;
	return LF_TQM_WORLD(world)->attributes[attribute];
}

static gint
w_get_player_gold(LfQuestWorld *world)
{
	return LF_TQM_WORLD(world)->gold;
}

static void
w_set_player_gold(
	LfQuestWorld *world,
	gint          gold
){
	LF_TQM_WORLD(world)->gold = gold;
}

static gint
w_get_reputation(
	LfQuestWorld *world,
	gint          faction
){
	return GPOINTER_TO_INT(g_hash_table_lookup(LF_TQM_WORLD(world)->reputation,
	                                           GINT_TO_POINTER(faction)));
}

static void
w_change_reputation(
	LfQuestWorld *world,
	gint          faction,
	gint          delta
){
	LfTqmWorld *self;

	self = LF_TQM_WORLD(world);
	g_hash_table_insert(self->reputation, GINT_TO_POINTER(faction),
	                    GINT_TO_POINTER(w_get_reputation(world, faction) + delta));
	tqm_log(self, "reputation:%d:%d", faction, delta);
}

static void
w_change_legal_reputation(
	LfQuestWorld *world,
	gint          delta
){
	tqm_log(LF_TQM_WORLD(world), "legal:%d", delta);
}

static gint
w_get_environment(
	LfQuestWorld       *world,
	LfQuestEnvironment  what
){
	return LF_TQM_WORLD(world)->environment[what];
}

static gboolean
w_is_player_in_town(LfQuestWorld *world)
{
	return LF_TQM_WORLD(world)->in_town;
}

/* places: a building per place; others: invented names */
static gboolean
w_bind_resource(
	LfQuestWorld    *world,
	LfQuest         *quest,
	guint64          uid,
	guint            resource,
	LfQuestBinding  *binding,
	GError         **error
){
	LfTqmWorld *self;
	const LfQuestResource *r;
	const gchar *prefix;

	(void)uid;
	self = LF_TQM_WORLD(world);
	r = lf_quest_get_resource(quest, resource);
	if (self->fail_bind) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no site for %s", r->name);
		return FALSE;
	}
	switch (r->kind) {
	case LF_QUEST_RESOURCE_PLACE:
		if (!self->bind_places)
			return FALSE;
		binding->site_kind = LF_QUEST_SITE_BUILDING;
		binding->map_x = 100 + (gint)resource;
		binding->map_y = 200;
		binding->location_name = g_strdup("Testburg");
		binding->region_name = g_strdup("Testshire");
		binding->place_name = g_strdup_printf("Site-%s", r->name);
		prefix = "Site";
		break;
	case LF_QUEST_RESOURCE_PERSON:
		binding->faction_name = g_strdup("Test Guild");
		binding->location_name = g_strdup("Testburg");
		prefix = "Npc";
		break;
	case LF_QUEST_RESOURCE_ITEM:
		prefix = "Thing";
		break;
	case LF_QUEST_RESOURCE_FOE:
		prefix = "Beast";
		break;
	default:
		return FALSE;
	}
	g_free(binding->name);
	if (g_hash_table_contains(self->names, r->name))
		binding->name = g_strdup((const gchar *)g_hash_table_lookup(self->names, r->name));
	else
		binding->name = g_strdup_printf("%s-%s", prefix, r->name);
	return TRUE;
}

static void
w_quest_ended(
	LfQuestWorld *world,
	LfQuest      *quest,
	guint64       uid
){
	(void)uid;
	tqm_log(LF_TQM_WORLD(world), "ended:%s", lf_quest_get_name(quest));
}

static gboolean
w_is_player_at(
	LfQuestWorld         *world,
	const LfQuestBinding *site
){
	LfTqmWorld *self;

	self = LF_TQM_WORLD(world);
	return self->here_kind == site->site_kind && self->here_x == site->map_x &&
	       self->here_y == site->map_y;
}

static gboolean
w_is_player_at_type(
	LfQuestWorld *world,
	gint          p1,
	gint          p2,
	gint          p3
){
	LfTqmWorld *self;

	(void)p3;
	self = LF_TQM_WORLD(world);
	return self->at_type_p1 == p1 && self->at_type_p2 == p2;
}

static gint
w_get_travel_minutes(
	LfQuestWorld         *world,
	const LfQuestBinding *site
){
	(void)world;
	(void)site;
	return 2880;
}

static void
w_place_resource(
	LfQuestWorld         *world,
	LfQuest              *quest,
	guint64               uid,
	guint                 resource,
	const LfQuestBinding *site,
	gint                  marker
){
	(void)uid;
	tqm_log(LF_TQM_WORLD(world), "place:%s:%s:%d", res_name(quest, (gint)resource),
	     site->name != NULL ? site->name : "-", marker);
}

static void
w_resource_changed(
	LfQuestWorld *world,
	LfQuest      *quest,
	guint64       uid,
	guint         resource,
	guint         flags
){
	(void)uid;
	tqm_log(LF_TQM_WORLD(world), "flags:%s:%u", res_name(quest, (gint)resource), flags);
}

static gboolean
w_player_has_item(
	LfQuestWorld *world,
	LfQuest      *quest,
	guint64       uid,
	guint         item
){
	g_autofree gchar *key = NULL;

	(void)quest;
	key = held_key(uid, item);
	return g_hash_table_contains(LF_TQM_WORLD(world)->held, key);
}

static void
w_give_item(
	LfQuestWorld      *world,
	LfQuest           *quest,
	guint64            uid,
	guint              item,
	gint               target,
	LfQuestGivePcMode  mode
){
	LfTqmWorld *self;

	self = LF_TQM_WORLD(world);
	if (target < 0)
		lf_tqm_world_set_held(self, uid, item, TRUE);
	tqm_log(self, "give:%s:%s:%s", res_name(quest, (gint)item), res_name(quest, target),
	     lf_enum_to_nick(LF_TYPE_QUEST_GIVE_PC_MODE, (gint)mode));
}

static void
w_take_item(
	LfQuestWorld *world,
	LfQuest      *quest,
	guint64       uid,
	guint         item
){
	LfTqmWorld *self;

	self = LF_TQM_WORLD(world);
	lf_tqm_world_set_held(self, uid, item, FALSE);
	tqm_log(self, "take:%s", res_name(quest, (gint)item));
}

static gint
w_spawn_foe(
	LfQuestWorld *world,
	LfQuest      *quest,
	guint64       uid,
	guint         foe,
	gint          count,
	gboolean      send
){
	LfTqmWorld *self;

	(void)uid;
	self = LF_TQM_WORLD(world);
	if (!self->spawn_ok)
		return 0;
	tqm_log(self, "spawn:%s:%d:%d", res_name(quest, (gint)foe), count, send ? 1 : 0);
	return count;
}

static void
w_foe_command(
	LfQuestWorld      *world,
	LfQuest           *quest,
	guint64            uid,
	guint              foe,
	LfQuestFoeCommand  command,
	gint               value,
	const gchar       *text
){
	(void)uid;
	(void)text;
	tqm_log(LF_TQM_WORLD(world), "foe:%s:%s:%d",
	     lf_enum_to_nick(LF_TYPE_QUEST_FOE_COMMAND, (gint)command),
	     res_name(quest, (gint)foe), value);
}

static void
w_show_message(
	LfQuestWorld        *world,
	LfQuest             *quest,
	guint64              uid,
	LfQuestMessageKind   kind,
	guint                message,
	const gchar * const *lines
){
	(void)quest;
	(void)uid;
	tqm_log(LF_TQM_WORLD(world), "message:%s:%u:%s",
	     lf_enum_to_nick(LF_TYPE_QUEST_MESSAGE_KIND, (gint)kind), message,
	     lines != NULL && lines[0] != NULL ? lines[0] : "");
}

static void
w_show_prompt(
	LfQuestWorld        *world,
	LfQuest             *quest,
	guint64              uid,
	guint                prompt,
	guint                message,
	const gchar * const *lines,
	const gint          *buttons,
	guint                n_buttons
){
	LfTqmWorld *self;
	GString *list;
	guint i;

	(void)quest;
	(void)uid;
	(void)lines;
	self = LF_TQM_WORLD(world);
	self->last_prompt = prompt;
	list = g_string_new(NULL);
	for (i = 0; i < n_buttons; i++)
		g_string_append_printf(list, "%s%d", i > 0 ? "," : "", buttons[i]);
	tqm_log(self, "prompt:%u:%u:%s", prompt, message, list->str);
	g_string_free(list, TRUE);
}

static void
w_talk(
	LfQuestWorld    *world,
	LfQuest         *quest,
	guint64          uid,
	LfQuestTalkKind  kind,
	gint             place,
	gint             person,
	gint             item,
	guint            message
){
	(void)uid;
	tqm_log(LF_TQM_WORLD(world), "talk:%s:%s:%s:%s:%u",
	     lf_enum_to_nick(LF_TYPE_QUEST_TALK_KIND, (gint)kind),
	     res_name(quest, place), res_name(quest, person), res_name(quest, item), message);
}

static void
w_escort_face(
	LfQuestWorld *world,
	LfQuest      *quest,
	guint64       uid,
	guint         resource,
	gboolean      add
){
	(void)uid;
	tqm_log(LF_TQM_WORLD(world), "face:%s:%s", add ? "add" : "drop", res_name(quest, (gint)resource));
}

static void
w_reveal(
	LfQuestWorld         *world,
	const LfQuestBinding *site,
	gboolean              read_map
){
	tqm_log(LF_TQM_WORLD(world), "reveal:%s:%d", site->name != NULL ? site->name : "-", read_map ? 1 : 0);
}

static gboolean
w_teleport(
	LfQuestWorld         *world,
	const LfQuestBinding *site,
	gint                  marker
){
	tqm_log(LF_TQM_WORLD(world), "teleport:%s:%d", site->name != NULL ? site->name : "-", marker);
	return TRUE;
}

static void
w_play_media(
	LfQuestWorld     *world,
	LfQuestMediaKind  kind,
	gint              id,
	const gchar      *name
){
	tqm_log(LF_TQM_WORLD(world), "media:%s:%d:%s",
	     lf_enum_to_nick(LF_TYPE_QUEST_MEDIA_KIND, (gint)kind), id, name != NULL ? name : "-");
}

static void
w_player_effect(
	LfQuestWorld        *world,
	LfQuestPlayerEffect  effect,
	gint                 value,
	const gchar         *text
){
	tqm_log(LF_TQM_WORLD(world), "effect:%s:%d:%s",
	     lf_enum_to_nick(LF_TYPE_QUEST_PLAYER_EFFECT, (gint)effect), value,
	     text != NULL ? text : "-");
}

/* %pcn is "Testa Player"; everything else stays */
static gchar *
w_expand_macro(
	LfQuestWorld *world,
	LfQuest      *quest,
	guint64       uid,
	const gchar  *macro
){
	(void)world;
	(void)quest;
	(void)uid;
	if (g_strcmp0(macro, "%pcn") == 0)
		return g_strdup("Testa Player");
	return NULL;
}

static void
lf_tqm_world_iface_init(LfQuestWorldInterface *iface)
{
	iface->get_time = w_get_time;
	iface->get_player_level = w_get_player_level;
	iface->get_player_skill = w_get_player_skill;
	iface->get_player_attribute = w_get_player_attribute;
	iface->get_player_gold = w_get_player_gold;
	iface->set_player_gold = w_set_player_gold;
	iface->get_reputation = w_get_reputation;
	iface->change_reputation = w_change_reputation;
	iface->change_legal_reputation = w_change_legal_reputation;
	iface->get_environment = w_get_environment;
	iface->is_player_in_town = w_is_player_in_town;
	iface->bind_resource = w_bind_resource;
	iface->quest_ended = w_quest_ended;
	iface->is_player_at = w_is_player_at;
	iface->is_player_at_type = w_is_player_at_type;
	iface->get_travel_minutes = w_get_travel_minutes;
	iface->place_resource = w_place_resource;
	iface->resource_changed = w_resource_changed;
	iface->player_has_item = w_player_has_item;
	iface->give_item = w_give_item;
	iface->take_item = w_take_item;
	iface->spawn_foe = w_spawn_foe;
	iface->foe_command = w_foe_command;
	iface->show_message = w_show_message;
	iface->show_prompt = w_show_prompt;
	iface->talk = w_talk;
	iface->escort_face = w_escort_face;
	iface->reveal = w_reveal;
	iface->teleport = w_teleport;
	iface->play_media = w_play_media;
	iface->player_effect = w_player_effect;
	iface->expand_macro = w_expand_macro;
}

/* --- invented Daggerfall Unity tables --- */

static const struct {
	LfQuestDfuTable  table;
	const gchar     *file;
	const gchar     *text;
} tables[] = {
	{ LF_QUEST_DFU_TABLE_PLACES, "Quests-Places.txt",
	  "-- invented test places\n"
	  "schema: *name,p1,p2,p3\n"
	  "tavern,   0, 15, 0\n"
	  "townhall, 0, 17, -1   // an inline comment\n"
	  "cave,     1, 6, -1\n"
	  "village,  2, 1, 0\n"
	  "capital,  0x3001, 0x0002, -1\n" },
	{ LF_QUEST_DFU_TABLE_FOES, "Quests-Foes.txt",
	  "schema: id,*name\n"
	  "0,   Rat\n"
	  "7,   Goblin\n"
	  "129, Bandit_Lord\n" },
	{ LF_QUEST_DFU_TABLE_ITEMS, "Quests-Items.txt",
	  "schema: *name,p1,p2\n"
	  "letter,  9, 5\n"
	  "trinket, 25, -1\n"
	  "amulet,  4, 2\n" },
	{ LF_QUEST_DFU_TABLE_FACTIONS, "Quests-Factions.txt",
	  "schema: *name,p1,p2,p3\n"
	  "Innkeeper,     0, 15, 0\n"
	  "Questor,       0, 21, 0\n"
	  "Local_3.1,     0, -3, 1\n"
	  "Temple,        0, -2, 9\n"
	  "The_Watch,     0, -1, 77\n"
	  "Sir_Testalot,  0, -1, 500\n" },
	{ LF_QUEST_DFU_TABLE_GLOBAL_VARS, "Quests-GlobalVars.txt",
	  "schema: id,*name\n"
	  "0, TestFlagA\n"
	  "7, TestFlagB\n" },
	{ LF_QUEST_DFU_TABLE_STATIC_MESSAGES, "Quests-StaticMessages.txt",
	  "schema: id,*name\n"
	  "0,    Message\n"
	  "1000, QuestorOffer\n"
	  "1001, RefuseQuest\n"
	  "1002, AcceptQuest\n"
	  "1003, QuestFail\n"
	  "1004, QuestComplete\n"
	  "1010, QuestLogEntry\n" },
	{ LF_QUEST_DFU_TABLE_DISEASES, "Quests-Diseases.txt",
	  "schema: id,*name\n"
	  "3, Test_Pox\n" },
	{ LF_QUEST_DFU_TABLE_SPELLS, "Quests-Spells.txt",
	  "schema: id,*name\n"
	  "12, Test_Light\n" },
	{ LF_QUEST_DFU_TABLE_SOUNDS, "Quests-Sounds.txt",
	  "schema: id,*name\n"
	  "44, test_bell\n" }
};

LfQuestDfuTables *
lf_tqm_tables(void)
{
	LfQuestDfuTables *t;
	guint i;

	t = lf_quest_dfu_tables_new();
	for (i = 0; i < G_N_ELEMENTS(tables); i++) {
		g_autoptr(GError) error = NULL;

		g_assert_true(lf_quest_dfu_tables_load_text(t, tables[i].table, tables[i].text, &error));
		g_assert_no_error(error);
	}
	return t;
}

void
lf_tqm_write_tables(const gchar *dir)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS(tables); i++) {
		g_autofree gchar *path = NULL;
		g_autoptr(GError) error = NULL;

		path = g_build_filename(dir, tables[i].file, NULL);
		g_assert_true(g_file_set_contents(path, tables[i].text, -1, &error));
		g_assert_no_error(error);
	}
}

/* --- invented quests --- */

const gchar *lf_tqm_quest_main =
	"Quest: TQMAIN\n"
	"DisplayName: The Lantern Errand\n"
	"-- An invented quest for the hermetic tests.\n"
	"\n"
	"QRC:\n"
	"\n"
	"QuestorOffer:  [1000]\n"
	"<ce>Carry this lamp to _inn_ in __inn_, %pcn.\n"
	"\n"
	"QuestComplete:  [1004]\n"
	"Well done, here are =reward_ coins.\n"
	"\n"
	"QuestLogEntry:  [1010]\n"
	"I must reach _inn_ within =deadline_ days.\n"
	"\n"
	"Message:  1011\n"
	"The lamp _lantern_ glows.\n"
	"<--->\n"
	"The lamp _lantern_ flickers.\n"
	"\n"
	"Message:  1012\n"
	"_knight_ nods.\n"
	"\n"
	"Message:  1013\n"
	"You reach ___inn_.\n"
	"\n"
	"Message:  1014\n"
	"Light the lamp?\n"
	"\n"
	"Message:  1015\n"
	"Something squeaks.\n"
	"\n"
	"QBN:\n"
	"Item _lantern_ trinket used 1011\n"
	"Item _reward_ gold range 10 to 20\n"
	"\n"
	"Person _giver_ group Questor anyInfo 1012\n"
	"Person _knight_ named Sir_Testalot male\n"
	"\n"
	"Place _inn_ remote tavern\n"
	"\n"
	"Clock _deadline_ 1.00:00 0 flag 1 range 0 1\n"
	"\n"
	"Foe _rats_ is 2 Rat\n"
	"\n"
	"--\tQuest start-up:\n"
	"\tlog 1010 step 0\n"
	"\tstart timer _deadline_\n"
	"\tget item _lantern_\n"
	"\tplace foe _rats_ at _inn_\n"
	"\tpc at _inn_ set _arrived_ saying 1013\n"
	"\n"
	"variable _arrived_\n"
	"TestFlagB _flagged_\n"
	"\n"
	"_deadline_ task:\n"
	"\tend quest\n"
	"\n"
	"_prompted_ task:\n"
	"\twhen _arrived_\n"
	"\tprompt 1014 yes _yes_ no _no_\n"
	"\n"
	"_yes_ task:\n"
	"\tsay 1011\n"
	"\tsetvar _flagged_\n"
	"\n"
	"_no_ task:\n"
	"\tsay 1012\n"
	"\n"
	"_hunt_ task:\n"
	"\twhen _flagged_\n"
	"\tcreate foe _rats_ every 1 minutes 3 times with 100% success msg 1015\n"
	"\n"
	"_ratsdead_ task:\n"
	"\tkilled 2 _rats_\n"
	"\n"
	"_delivered_ task:\n"
	"\ttoting _lantern_ and _giver_ clicked saying 1012\n"
	"\n"
	"_finish_ task:\n"
	"\twhen _ratsdead_ and _delivered_\n"
	"\ttake _lantern_ from pc\n"
	"\tgive pc _reward_\n"
	"\tstart quest TQSUB\n"
	"\tend quest\n"
	"\n"
	"until _finish_ performed:\n"
	"\tplay sound test_bell every 1 minutes 2 times\n";

const gchar *lf_tqm_quest_sub =
	"Quest: TQSUB\n"
	"QRC:\n"
	"Message:  1011\n"
	"A small favour.\n"
	"\n"
	"QBN:\n"
	"Item _prize_ gold range 5 to 5\n"
	"\n"
	"\tsay 1011\n"
	"\tgive pc _prize_\n"
	"\tend quest\n";

const gchar *lf_tqm_quest_all_actions =
	"Quest: TQALL\n"
	"QRC:\n"
	"Message:  1011\n"
	"Alpha.\n"
	"\n"
	"Message:  1012\n"
	"Beta.\n"
	"\n"
	"QBN:\n"
	"Item _thing_ letter\n"
	"Item _coins_ gold\n"
	"Person _npc_ group Innkeeper\n"
	"Person _lord_ faction The_Watch\n"
	"Person _priest_ factiontype Temple female local atHome\n"
	"Place _spot_ remote tavern\n"
	"Place _keep_ permanent capital\n"
	"Foe _beast_ is Goblin\n"
	"Clock _timer_ 00:30\n"
	"\n"
	"\tsay 1011\n"
	"\tplay sound test_bell every 2 minutes 3 times\n"
	"\tstart task _t1_\n"
	"\tclear _t2_ _t3_\n"
	"\tunset _t3_\n"
	"\tpick one of _t1_ _t2_\n"
	"\tlog 1011 step 1\n"
	"\tremove log step 1\n"
	"\tjournal note 1012\n"
	"\tplay video 4\n"
	"\tpc at _spot_ set _t1_\n"
	"\tpc at any tavern do _t2_\n"
	"\tcreate npc at _spot_\n"
	"\tcreate npc _npc_\n"
	"\tplace npc _npc_ at _spot_ marker 1\n"
	"\tplace item _thing_ at _spot_ anymarker\n"
	"\tplace foe _beast_ at _keep_\n"
	"\tgive pc _thing_ notify 1011\n"
	"\tgive item _thing_ to _beast_\n"
	"\tget item _coins_\n"
	"\ttake _thing_ from pc saying 1012\n"
	"\tstart timer _timer_\n"
	"\tstop timer _timer_\n"
	"\tcreate foe _beast_ every 5 minutes indefinitely with 50% success\n"
	"\tsend _beast_ every 5 minutes 2 times with 50% success\n"
	"\thide npc _npc_\n"
	"\trestore npc _npc_\n"
	"\tadd _npc_ face saying 1011\n"
	"\tdrop _npc_ face\n"
	"\tadd foe _beast_ face\n"
	"\tdrop foe _beast_ face\n"
	"\tadd _npc_ as questor\n"
	"\tdrop _npc_ as questor\n"
	"\tstart quest TQSUB\n"
	"\trun quest TQSUB then _t1_ or _t2_\n"
	"\tchange repute with _lord_ by +5\n"
	"\trepute with _lord_ exceeds 3 do _t1_\n"
	"\treveal _keep_ readmap\n"
	"\trestrain foe _beast_\n"
	"\tunrestrain foe _beast_\n"
	"\tmake _thing_ permanent\n"
	"\thave _thing_ set _t1_\n"
	"\t_thing_ used do _t2_\n"
	"\tteleport pc to _keep_\n"
	"\ttransfer pc inside _keep_ marker 2\n"
	"\tdialog link for location _spot_ person _npc_ item _thing_\n"
	"\tadd dialog for person _npc_\n"
	"\trumor mill 1012\n"
	"\tmake pc ill with Test_Pox\n"
	"\tcure Test_Pox\n"
	"\tcure vampirism\n"
	"\tcure lycanthropy\n"
	"\tcast Test_Light spell do _t1_\n"
	"\tcast Flame effect do _t2_\n"
	"\tcast Test_Light spell on _beast_\n"
	"\tcast Zap custom spell on _beast_\n"
	"\tremove foe _beast_\n"
	"\tlegal repute -3\n"
	"\tmute npc _npc_\n"
	"\tdestroy npc _lord_\n"
	"\tworldupdate blockAll TESTBLK.RDB variant v1\n"
	"\tenemies makehostile\n"
	"\tkill foe _beast_\n"
	"\tpay 10 gold do _t1_ otherwise do _t2_\n"
	"\tchange foe _beast_ infighting true\n"
	"\tchange foe _beast_ team 3\n"
	"\tplay song song_test\n"
	"\tsetplayercrime Trespassing\n"
	"\tspawncityguards immediate\n"
	"\ttrain pc Etiquette\n"
	"\tpromptmulti 1011 1:Yes _t1_ 2:No _t2_ 3 _t3_\n"
	"\tprompt 1012 yes _t1_ no _t2_\n"
	"\tend quest saying 1012\n"
	"\n"
	"variable _t1_\n"
	"variable _t2_\n"
	"variable _t3_\n"
	"\n"
	"_conds_ task:\n"
	"\twhen pc enters village\n"
	"\twhen Sir_Testalot is available\n"
	"\twhen repute with Sir_Testalot is at least 10\n"
	"\twhen skill Etiquette is at least 20\n"
	"\twhen attribute Luck is at least 30\n"
	"\twhen _t1_ or not _t2_\n"
	"\tclicked npc _npc_ say 1011\n"
	"\tclicked _npc_ and at least 5 gold otherwise do _t3_\n"
	"\tclicked item _thing_ say 1012\n"
	"\tlevel 3 completed\n"
	"\tinjured _beast_ saying 1011\n"
	"\tkilled 2 _beast_ saying 1012\n"
	"\ttoting _thing_ and _npc_ clicked saying 1011\n"
	"\tdaily from 06:00 to 18:00\n"
	"\tdropped _thing_ at _spot_ saying 1012\n"
	"\tseason winter\n"
	"\tweather rain\n"
	"\tclimate base temperate\n"
	"\tclicked foe _beast_\n"
	"\tclicked foe _beast_ say 1011\n";

LfQuest *
lf_tqm_parse(const gchar *text)
{
	g_autoptr(LfQuestDfuTables) t = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) warnings = NULL;
	LfQuest *quest;
	guint i;

	t = lf_tqm_tables();
	quest = lf_quest_new_from_dfu_text(text, t, 0, &warnings, &error);
	g_assert_no_error(error);
	g_assert_nonnull(quest);
	for (i = 0; warnings != NULL && warnings[i] != NULL; i++)
		g_test_message("parse warning: %s", warnings[i]);
	return quest;
}

LfQuest *
lf_tqm_loader(
	LfQuestMachine  *machine,
	const gchar     *name,
	gpointer         user_data,
	GError         **error
){
	(void)machine;
	(void)user_data;
	if (g_ascii_strcasecmp(name, "TQMAIN") == 0)
		return lf_tqm_parse(lf_tqm_quest_main);
	if (g_ascii_strcasecmp(name, "TQSUB") == 0)
		return lf_tqm_parse(lf_tqm_quest_sub);
	if (g_ascii_strcasecmp(name, "TQALL") == 0)
		return lf_tqm_parse(lf_tqm_quest_all_actions);
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no test quest %s", name);
	return NULL;
}
