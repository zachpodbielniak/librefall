/*
 * test-transmog.c - the appearance collection and transmogrification (M21, U21.2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: items come from the synthetic templates of the session world
 * (fixtures/lf-test-session.c), the shop from the economy fixture.  Covers
 * the appearance ids and kinds, the slot / armour weight / weapon type
 * rules, collecting on every way an item comes into the keeping (looted,
 * picked up, rewarded, bought and then sold unworn), the option, the
 * counters, the cost and the refusals, outfits, the drawn look, the saved
 * forms (the state, the item's look, the section through a real save and
 * load, the account file), the two windows driven by clicks, the
 * shopkeepers' button and lf.transmog from Lua.
 */

#include <librefall.h>
#include <libregnum.h>

#include <string.h>

#include "items/lf-items-private.h"
#include "transmog/lf-transmog-private.h"
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"
#include "fixtures/lf-test-writer.h"
#include "economy/lf-economy-private.h"

#define PLATE_STEEL   (LF_ITEM_ARMOR_PLATE_BASE + 1)
#define PLATE_IRON    (LF_ITEM_ARMOR_PLATE_BASE)
#define PLATE_DAEDRIC (LF_ITEM_ARMOR_PLATE_BASE + 9)

/* armour group indices (DFU Armor) and weapon group indices (DFU Weapons) */
enum {
	ARMOR_CUIRASS = 0,
	ARMOR_GAUNTLETS,
	ARMOR_GREAVES,
	ARMOR_LEFT_PAULDRON,
	ARMOR_RIGHT_PAULDRON,
	ARMOR_HELM,
	ARMOR_BOOTS,
	ARMOR_BUCKLER,
	ARMOR_ROUND_SHIELD,
	ARMOR_KITE_SHIELD
};

enum {
	WEAPON_DAGGER = 0,
	WEAPON_BROADSWORD = 5,
	WEAPON_KATANA = 8,
	WEAPON_CLAYMORE = 9,
	WEAPON_SHORT_BOW = 16,
	WEAPON_LONG_BOW = 17,
	WEAPON_ARROW = 18
};

typedef struct {
	LfTsWorld    world;
	LfSession   *session;
	LfPlayer    *player;       /* borrowed */
	LfTransmog  *transmog;     /* borrowed */
	LfSaveGame  *save;         /* borrowed */
	gchar       *dir;
	guint        unlocked;     /* appearance-unlocked events seen */
	guint        applied;      /* transmog-applied events seen */
	gchar       *last_name;
	gchar       *last_look;
	gint         last_cost;
	gint64       last_collected;
	GPtrArray   *messages;
} Tm;

/* ------------------------------------------------------------------ */
/* fixture                                                             */
/* ------------------------------------------------------------------ */

static gboolean
on_unlocked(
	LfHookEvent *event,
	gpointer     user_data
){
	Tm *t;

	t = (Tm *)user_data;
	g_assert_true(LF_IS_ITEM(lf_hook_event_get_subject(event)));
	t->unlocked++;
	g_free(t->last_name);
	t->last_name = g_strdup(lf_hook_event_get_string(event, "appearance"));
	t->last_collected = lf_hook_event_get_int(event, "collected", -1);
	g_assert_nonnull(lf_hook_event_get_string(event, "slot"));
	g_assert_nonnull(lf_hook_event_get_string(event, "kind"));
	return FALSE;
}

static gboolean
on_applied(
	LfHookEvent *event,
	gpointer     user_data
){
	Tm *t;

	t = (Tm *)user_data;
	g_assert_true(LF_IS_ITEM(lf_hook_event_get_subject(event)));
	t->applied++;
	g_free(t->last_look);
	t->last_look = g_strdup(lf_hook_event_get_string(event, "look"));
	t->last_cost = (gint)lf_hook_event_get_int(event, "cost", -1);
	return FALSE;
}

static void
on_message(
	LfSession   *session,
	const gchar *text,
	gpointer     user_data
){
	(void)session;
	g_ptr_array_add(((Tm *)user_data)->messages, g_strdup(text));
}

static void
tm_setup(
	Tm            *t,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;

	(void)data;
	t->dir = g_build_filename(g_get_user_data_dir(), "transmog-saves", NULL);
	g_assert_cmpint(g_mkdir_with_parents(t->dir, 0700), ==, 0);
	lf_ts_world_setup(&t->world);
	lf_tm_add_m3_data(t->world.arena2);
	g_object_set(t->world.config, "debug-seed", 7, "debug-fixed-dt", 1.0 / 60.0, "saves-dir", t->dir, NULL);
	t->session = lf_ts_world_new_session(&t->world);
	options = lf_new_game_options_new_from_config(t->world.config);
	g_assert_true(lf_new_game_start(t->session, options, &error));
	g_assert_no_error(error);
	t->player = lf_session_get_player(t->session);
	t->transmog = lf_transmog_get_for_session(t->session);
	g_assert_nonnull(t->transmog);
	g_assert_true(lf_transmog_attach(t->session) == t->transmog);
	t->save = lf_session_get_save_game(t->session);
	/* no account file: the collection is the character's alone */
	lf_transmog_set_account_file(t->transmog, NULL);
	t->messages = g_ptr_array_new_with_free_func(g_free);
	lf_hook_bus_connect(t->world.hooks, LF_HOOK_APPEARANCE_UNLOCKED, on_unlocked, t, NULL, 0);
	lf_hook_bus_connect(t->world.hooks, LF_HOOK_TRANSMOG_APPLIED, on_applied, t, NULL, 0);
	g_signal_connect(t->session, "message", G_CALLBACK(on_message), t);
	/* the starting gear is collected already; start the counts from a bare pack and nothing collected */
	{
		LfEquipTable *equipment;
		guint slot;

		equipment = lf_entity_get_equipment(LF_ENTITY(t->player));
		for (slot = 0; slot < LF_EQUIP_SLOT_COUNT; slot++) {
			LfItem *worn;

			worn = lf_equip_table_get_item(equipment, (LfEquipSlot)slot);
			if (worn != NULL)
				lf_equip_table_unequip(equipment, worn);
		}
		lf_item_collection_clear(lf_entity_get_items(LF_ENTITY(t->player)));
	}
	lf_transmog_reset_character(t->transmog);
	lf_transmog_sync(t->transmog);
	g_assert_cmpuint(lf_transmog_get_count(t->transmog), ==, 0);
}

static void
tm_teardown(
	Tm            *t,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&t->session);
	g_clear_pointer(&t->messages, g_ptr_array_unref);
	g_free(t->last_name);
	g_free(t->last_look);
	g_free(t->dir);
	lf_ts_world_teardown(&t->world);
}

static LfItemTemplateTable *
templates_of(Tm *t)
{
	return lf_session_get_item_templates(t->session);
}

static LfItemCollection *
pack_of(Tm *t)
{
	return lf_entity_get_items(LF_ENTITY(t->player));
}

static LfItem *
make_armor(
	Tm   *t,
	gint  index,
	gint  material
){
	g_autoptr(GError) error = NULL;
	LfItem *item;

	item = lf_item_new_armor(templates_of(t), index, material, &error);
	g_assert_no_error(error);
	g_assert_nonnull(item);
	return item;
}

static LfItem *
make_weapon(
	Tm   *t,
	gint  index,
	gint  material
){
	g_autoptr(GError) error = NULL;
	LfItem *item;

	item = lf_item_new_weapon(templates_of(t), index, material, &error);
	g_assert_no_error(error);
	g_assert_nonnull(item);
	return item;
}

static LfItem *
make_item(
	Tm          *t,
	LfItemGroup  group,
	gint         index
){
	g_autoptr(GError) error = NULL;
	LfItem *item;

	item = lf_item_new(templates_of(t), group, index, &error);
	g_assert_no_error(error);
	g_assert_nonnull(item);
	return item;
}

/* the appearance id of @item (the test owns the string) */
static gchar *
id_of(LfItem *item)
{
	gchar *id;

	id = lf_transmog_get_appearance_id(item);
	g_assert_nonnull(id);
	return id;
}

/* an item of @group (men's clothing) in @slot other than template @skip; the first such */
static LfItem *
find_clothing(
	Tm          *t,
	LfEquipSlot  slot,
	gint         skip
){
	guint count;
	guint i;

	count = lf_item_template_table_get_group_count(templates_of(t), LF_ITEM_GROUP_MENS_CLOTHING);
	for (i = 0; i < count; i++) {
		LfItem *item;

		item = make_item(t, LF_ITEM_GROUP_MENS_CLOTHING, (gint)i);
		if (lf_item_get_equip_slot(item) == slot && lf_item_get_template_index(item) != skip)
			return item;
		g_object_unref(item);
	}
	return NULL;
}

/* ------------------------------------------------------------------ */
/* ids and kinds                                                       */
/* ------------------------------------------------------------------ */

static void
test_ids(
	Tm            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) steel = NULL;
	g_autoptr(LfItem) steel2 = NULL;
	g_autoptr(LfItem) iron = NULL;
	g_autoptr(LfItem) sword = NULL;
	g_autoptr(LfItem) arrow = NULL;
	g_autoptr(LfItem) ring = NULL;
	g_autoptr(LfItem) gold = NULL;
	g_autoptr(LfItem) stand_in = NULL;
	g_autofree gchar *steel_id = NULL;
	g_autofree gchar *steel2_id = NULL;
	g_autofree gchar *iron_id = NULL;
	g_autofree gchar *sword_id = NULL;
	g_autofree gchar *back_id = NULL;

	(void)data;
	steel = make_armor(t, ARMOR_CUIRASS, PLATE_STEEL);
	steel2 = make_armor(t, ARMOR_CUIRASS, PLATE_STEEL);
	iron = make_armor(t, ARMOR_CUIRASS, PLATE_IRON);
	sword = make_weapon(t, WEAPON_KATANA, 1);
	steel_id = id_of(steel);
	steel2_id = id_of(steel2);
	iron_id = id_of(iron);
	sword_id = id_of(sword);

	/* "gG.tT.mM.vV": the group, the template, the material, the shape */
	g_assert_true(g_str_has_prefix(steel_id, "g2.t102.m513.v"));
	g_assert_true(g_str_has_prefix(sword_id, "g3.t121.m1.v"));
	g_assert_cmpstr(steel_id, ==, steel2_id);
	g_assert_cmpstr(steel_id, !=, iron_id);
	g_assert_cmpstr(steel_id, !=, sword_id);

	/* a gear tier is a frame colour, not a look */
	lf_item_set_tier(steel2, LF_ITEM_TIER_EPIC);
	g_free(steel2_id);
	steel2_id = id_of(steel2);
	g_assert_cmpstr(steel_id, ==, steel2_id);

	/* what has no look: ammunition, jewellery, gold */
	arrow = make_weapon(t, WEAPON_ARROW, 0);
	ring = make_item(t, LF_ITEM_GROUP_JEWELLERY, 0);
	gold = lf_item_new_gold(templates_of(t), 50);
	g_assert_null(lf_transmog_get_appearance_id(arrow));
	g_assert_null(lf_transmog_get_appearance_id(ring));
	g_assert_null(lf_transmog_get_appearance_id(gold));
	g_assert_null(lf_transmog_get_kind(ring));
	g_assert_cmpint(lf_transmog_get_item_state(t->transmog, ring), ==, LF_APPEARANCE_STATE_NONE);
	g_assert_null(lf_transmog_describe_item(t->transmog, ring));

	/* the stand-in of an id has the id's template and material */
	stand_in = lf_transmog_new_look_item(templates_of(t), steel_id, &error);
	g_assert_no_error(error);
	g_assert_nonnull(stand_in);
	g_assert_cmpint(lf_item_get_template_index(stand_in), ==, 102);
	g_assert_cmpint(lf_item_get_material(stand_in), ==, PLATE_STEEL);
	back_id = id_of(stand_in);
	g_assert_cmpstr(back_id, ==, steel_id);

	/* ids that name nothing are refused, never crash */
	{
		static const gchar *const bad[] = {
			"", "nonsense", "g2.t102.m513", "g2.t102.m513.v0x", "g2.t99999.m0.v0", "g3.t102.m513.v0",
			"g2.t1.m0.v0", "hidden.head", "g2.t102.m513.v0.extra"
		};
		guint i;

		for (i = 0; i < G_N_ELEMENTS(bad); i++) {
			g_autoptr(LfItem) none = NULL;

			g_clear_error(&error);
			none = lf_transmog_new_look_item(templates_of(t), bad[i], &error);
			g_assert_null(none);
			g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		}
	}
	g_assert_true(lf_transmog_is_hidden_id("hidden.cloak"));
	g_assert_false(lf_transmog_is_hidden_id(steel_id));
	g_assert_false(lf_transmog_is_hidden_id(NULL));
}

static void
test_kinds(
	Tm            *t,
	gconstpointer  data
){
	g_autoptr(LfItem) leather = NULL;
	g_autoptr(LfItem) chain = NULL;
	g_autoptr(LfItem) plate = NULL;
	g_autoptr(LfItem) buckler = NULL;
	g_autoptr(LfItem) katana = NULL;
	g_autoptr(LfItem) claymore = NULL;
	g_autoptr(LfItem) bow = NULL;
	g_autofree gchar *kind = NULL;

	(void)data;
	leather = make_armor(t, ARMOR_CUIRASS, LF_ITEM_ARMOR_LEATHER);
	chain = make_armor(t, ARMOR_CUIRASS, LF_ITEM_ARMOR_CHAIN);
	plate = make_armor(t, ARMOR_CUIRASS, PLATE_DAEDRIC);
	buckler = make_armor(t, ARMOR_BUCKLER, PLATE_STEEL);
	katana = make_weapon(t, WEAPON_KATANA, 3);
	claymore = make_weapon(t, WEAPON_CLAYMORE, 3);
	bow = make_weapon(t, WEAPON_SHORT_BOW, 0);

	kind = lf_transmog_get_kind(leather);
	g_assert_cmpstr(kind, ==, "armor-leather");
	g_free(kind);
	kind = lf_transmog_get_kind(chain);
	g_assert_cmpstr(kind, ==, "armor-chain");
	g_free(kind);
	kind = lf_transmog_get_kind(plate);
	g_assert_cmpstr(kind, ==, "armor-plate");
	g_free(kind);
	kind = lf_transmog_get_kind(buckler);
	g_assert_cmpstr(kind, ==, "shield");
	g_free(kind);
	kind = lf_transmog_get_kind(katana);
	g_assert_true(g_str_has_prefix(kind, "weapon-"));
	g_assert_true(g_str_has_suffix(kind, "-1h"));
	g_free(kind);
	kind = lf_transmog_get_kind(claymore);
	g_assert_true(g_str_has_suffix(kind, "-2h"));
	g_free(kind);
	kind = lf_transmog_get_kind(bow);
	g_assert_true(g_str_has_prefix(kind, "weapon-"));
}

/* ------------------------------------------------------------------ */
/* collecting                                                          */
/* ------------------------------------------------------------------ */

static void
test_unlock_ways(
	Tm            *t,
	gconstpointer  data
){
	g_autoptr(LfItemCollection) pile = NULL;
	g_autoptr(LfItem) looted = NULL;
	g_autoptr(LfItem) rewarded = NULL;
	g_autoptr(LfItem) crafted_twin = NULL;
	g_autoptr(LfItem) bag_a = NULL;
	g_autoptr(LfItem) bag_b = NULL;
	g_autoptr(LfItemCollection) bag = NULL;
	g_autofree gchar *looted_id = NULL;
	g_autofree gchar *rewarded_id = NULL;
	g_autofree gchar *bag_a_id = NULL;
	g_autofree gchar *bag_b_id = NULL;
	g_autofree gchar *line = NULL;
	guint before;

	(void)data;
	before = lf_transmog_get_count(t->transmog);
	g_assert_cmpuint(before, ==, 0);

	/* --- looted: a pile of a corpse or chest handed to the pack --- */
	pile = lf_item_collection_new();
	looted = make_armor(t, ARMOR_HELM, PLATE_STEEL);
	looted_id = id_of(looted);
	lf_item_collection_add(pile, looted);
	g_assert_cmpint(lf_transmog_get_item_state(t->transmog, looted), ==, LF_APPEARANCE_STATE_NOT_COLLECTED);
	line = lf_transmog_describe_item(t->transmog, looted);
	g_assert_cmpstr(line, ==, "Appearance not collected");
	g_free(line);
	g_assert_false(lf_transmog_is_collected(t->transmog, looted_id));
	g_assert_true(lf_item_collection_transfer(pile, looted, pack_of(t)));
	g_assert_true(lf_transmog_is_collected(t->transmog, looted_id));
	g_assert_cmpuint(lf_transmog_get_count(t->transmog), ==, 1);
	g_assert_cmpuint(t->unlocked, ==, 1);
	g_assert_cmpstr(t->last_name, ==, looted_id);
	g_assert_cmpint(t->last_collected, ==, 1);
	g_assert_cmpint(lf_transmog_get_item_state(t->transmog, looted), ==, LF_APPEARANCE_STATE_COLLECTED);
	line = lf_transmog_describe_item(t->transmog, looted);
	g_assert_cmpstr(line, ==, "Appearance collected");
	/* and the player was told */
	g_assert_cmpuint(t->messages->len, >=, 1);
	g_assert_nonnull(strstr((const gchar *)g_ptr_array_index(t->messages, t->messages->len - 1),
	                        "Appearance collected"));

	/* --- a quest reward or a crafted piece: straight into the pack --- */
	rewarded = make_weapon(t, WEAPON_BROADSWORD, 4);
	rewarded_id = id_of(rewarded);
	lf_item_collection_add(pack_of(t), rewarded);
	g_assert_true(lf_transmog_is_collected(t->transmog, rewarded_id));
	g_assert_cmpuint(t->unlocked, ==, 2);

	/* the same look again unlocks nothing */
	crafted_twin = make_weapon(t, WEAPON_BROADSWORD, 4);
	lf_item_collection_add(pack_of(t), crafted_twin);
	g_assert_cmpuint(t->unlocked, ==, 2);
	g_assert_cmpuint(lf_transmog_get_count(t->transmog), ==, 2);

	/* --- a whole bag at once --- */
	bag = lf_item_collection_new();
	bag_a = make_armor(t, ARMOR_BOOTS, LF_ITEM_ARMOR_CHAIN);
	bag_b = make_armor(t, ARMOR_GAUNTLETS, LF_ITEM_ARMOR_LEATHER);
	bag_a_id = id_of(bag_a);
	bag_b_id = id_of(bag_b);
	lf_item_collection_add(bag, bag_a);
	lf_item_collection_add(bag, bag_b);
	g_assert_cmpuint(lf_item_collection_transfer_all(bag, pack_of(t)), ==, 2);
	g_assert_true(lf_transmog_is_collected(t->transmog, bag_a_id));
	g_assert_true(lf_transmog_is_collected(t->transmog, bag_b_id));
	g_assert_cmpuint(lf_transmog_get_count(t->transmog), ==, 4);

	/* what is not wearable is not collected */
	{
		g_autoptr(LfItem) gold = NULL;
		g_autoptr(LfItem) arrow = NULL;

		gold = lf_item_new_gold(templates_of(t), 10);
		arrow = make_weapon(t, WEAPON_ARROW, 0);
		lf_item_collection_add(pack_of(t), gold);
		lf_item_collection_add(pack_of(t), arrow);
		g_assert_cmpuint(lf_transmog_get_count(t->transmog), ==, 4);
	}
}

static void
test_option_off(
	Tm            *t,
	gconstpointer  data
){
	g_autoptr(LfItem) cuirass = NULL;
	g_autoptr(LfItem) greaves = NULL;
	g_autofree gchar *cuirass_id = NULL;
	g_autofree gchar *greaves_id = NULL;
	g_autoptr(GError) error = NULL;

	(void)data;
	g_object_set(t->world.config, "transmog-enabled", FALSE, NULL);
	g_assert_false(lf_transmog_is_enabled(t->transmog));
	cuirass = make_armor(t, ARMOR_CUIRASS, PLATE_STEEL);
	cuirass_id = id_of(cuirass);
	lf_item_collection_add(pack_of(t), cuirass);
	g_assert_false(lf_transmog_is_collected(t->transmog, cuirass_id));
	g_assert_cmpuint(t->unlocked, ==, 0);
	g_assert_cmpint(lf_transmog_get_item_state(t->transmog, cuirass), ==, LF_APPEARANCE_STATE_NONE);
	g_assert_false(lf_transmog_note_item(t->transmog, cuirass));
	g_assert_false(lf_transmog_service_available(t->transmog));
	g_assert_false(lf_transmog_can_apply(t->transmog, cuirass, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* every item shows its own look, a stored look or not */
	lf_item_set_look(cuirass, LF_TRANSMOG_HIDDEN_HEAD);
	g_assert_true(lf_transmog_visual_item(t->world.config, cuirass) == cuirass);
	g_assert_false(lf_transmog_is_hidden_item(t->world.config, cuirass));

	/* on again: the next look at the keeping collects what it holds */
	g_object_set(t->world.config, "transmog-enabled", TRUE, NULL);
	greaves = make_armor(t, ARMOR_GREAVES, LF_ITEM_ARMOR_CHAIN);
	greaves_id = id_of(greaves);
	lf_item_collection_add(pack_of(t), greaves);
	g_assert_true(lf_transmog_is_collected(t->transmog, greaves_id));
	lf_transmog_sync(t->transmog);
	g_assert_true(lf_transmog_is_collected(t->transmog, cuirass_id));
}

static void
test_counters(
	Tm            *t,
	gconstpointer  data
){
	g_autoptr(LfItem) cuirass = NULL;
	g_autoptr(LfItem) twin = NULL;
	g_autoptr(LfItem) helm = NULL;
	g_autoptr(GPtrArray) rows = NULL;
	guint total;
	guint sum;
	guint slot;
	guint have;

	(void)data;
	total = lf_transmog_get_total(t->transmog);
	g_assert_cmpuint(total, >, 100);
	sum = 0;
	for (slot = 0; slot < LF_EQUIP_SLOT_COUNT; slot++) {
		guint in_slot;

		lf_transmog_get_slot_count(t->transmog, (LfEquipSlot)slot, &in_slot);
		sum += in_slot;
	}
	g_assert_cmpuint(sum, ==, total);

	/* a tiered cuirass: counted per slot, per tier */
	cuirass = make_armor(t, ARMOR_CUIRASS, PLATE_DAEDRIC);
	lf_item_set_tier(cuirass, LF_ITEM_TIER_RARE);
	lf_item_collection_add(pack_of(t), cuirass);
	have = lf_transmog_get_slot_count(t->transmog, LF_EQUIP_SLOT_CHEST_ARMOR, &sum);
	g_assert_cmpuint(have, ==, 1);
	g_assert_cmpuint(sum, >, 1);
	g_assert_cmpuint(lf_transmog_get_slot_count(t->transmog, LF_EQUIP_SLOT_HEAD, NULL), ==, 0);
	g_assert_cmpuint(lf_transmog_get_tier_count(t->transmog, LF_ITEM_TIER_RARE), ==, 1);
	g_assert_cmpuint(lf_transmog_get_tier_count(t->transmog, LF_ITEM_TIER_NONE), ==, 0);

	/* a better one of the same look raises its tier, a worse one does not */
	twin = make_armor(t, ARMOR_CUIRASS, PLATE_DAEDRIC);
	lf_item_set_tier(twin, LF_ITEM_TIER_EPIC);
	lf_item_collection_add(pack_of(t), twin);
	g_assert_cmpuint(lf_transmog_get_count(t->transmog), ==, 1);
	g_assert_cmpuint(lf_transmog_get_tier_count(t->transmog, LF_ITEM_TIER_EPIC), ==, 1);
	g_assert_cmpuint(lf_transmog_get_tier_count(t->transmog, LF_ITEM_TIER_RARE), ==, 0);
	{
		g_autoptr(LfItem) poor = NULL;

		poor = make_armor(t, ARMOR_CUIRASS, PLATE_DAEDRIC);
		lf_item_set_tier(poor, LF_ITEM_TIER_POOR);
		lf_item_collection_add(pack_of(t), poor);
		g_assert_cmpuint(lf_transmog_get_tier_count(t->transmog, LF_ITEM_TIER_EPIC), ==, 1);
	}

	/* the listing: by slot, filtered, sorted by name; hidden looks have no slot rows of their own */
	rows = lf_transmog_list(t->transmog, LF_EQUIP_SLOT_CHEST_ARMOR, LF_APPEARANCE_FILTER_COLLECTED);
	g_assert_cmpuint(rows->len, ==, 1);
	g_assert_true(lf_appearance_is_collected((LfAppearance *)g_ptr_array_index(rows, 0)));
	g_assert_cmpint(lf_appearance_get_slot((LfAppearance *)g_ptr_array_index(rows, 0)), ==,
	                LF_EQUIP_SLOT_CHEST_ARMOR);
	g_assert_cmpint(lf_appearance_get_tier((LfAppearance *)g_ptr_array_index(rows, 0)), ==, LF_ITEM_TIER_EPIC);
	g_assert_cmpstr(lf_appearance_get_kind((LfAppearance *)g_ptr_array_index(rows, 0)), ==, "armor-plate");
	g_assert_nonnull(strstr(lf_appearance_get_name((LfAppearance *)g_ptr_array_index(rows, 0)), "TestItem102"));
	g_clear_pointer(&rows, g_ptr_array_unref);
	rows = lf_transmog_list(t->transmog, LF_EQUIP_SLOT_CHEST_ARMOR, LF_APPEARANCE_FILTER_UNCOLLECTED);
	g_assert_cmpuint(rows->len, ==, sum - 1);
	g_clear_pointer(&rows, g_ptr_array_unref);
	rows = lf_transmog_list(t->transmog, LF_EQUIP_SLOT_CHEST_ARMOR, LF_APPEARANCE_FILTER_ALL);
	g_assert_cmpuint(rows->len, ==, sum);

	/* the collection's achievements follow the running total in the event */
	{
		g_autoptr(LfHookEvent) event = NULL;
		LfAchievements *achievements;

		achievements = lf_achievements_get_for_session(t->session);
		g_assert_nonnull(achievements);
		g_assert_false(lrg_achievement_is_unlocked(lf_achievements_get(achievements, "wardrobe-begun")));
		event = lf_hook_event_new(LF_HOOK_APPEARANCE_UNLOCKED);
		lf_hook_event_set_subject(event, G_OBJECT(cuirass));
		lf_hook_event_set_string(event, "appearance", "g2.t102.m521.v0");
		lf_hook_event_set_string(event, "slot", "chest-armor");
		lf_hook_event_set_string(event, "kind", "armor-plate");
		lf_hook_event_set_int(event, "collected", 25);
		lf_hook_bus_emit(t->world.hooks, event);
		g_assert_true(lrg_achievement_is_unlocked(lf_achievements_get(achievements, "wardrobe-begun")));
		g_assert_false(lrg_achievement_is_unlocked(lf_achievements_get(achievements, "wardrobe-grown")));
	}

	/* favourites */
	{
		g_autofree gchar *id = NULL;
		g_autoptr(LfAppearance) row = NULL;

		id = id_of(cuirass);
		g_assert_true(lf_transmog_set_favorite(t->transmog, id, TRUE));
		row = lf_transmog_get_appearance(t->transmog, id);
		g_assert_nonnull(row);
		g_assert_true(lf_appearance_is_favorite(row));
		helm = make_armor(t, ARMOR_HELM, PLATE_IRON);
		{
			g_autofree gchar *helm_id = id_of(helm);

			g_assert_false(lf_transmog_set_favorite(t->transmog, helm_id, TRUE));
			g_assert_null(lf_transmog_get_appearance(t->transmog, "g9.t9.m9.v9"));
		}
	}
}

/* ------------------------------------------------------------------ */
/* the rules and the cost                                              */
/* ------------------------------------------------------------------ */

/* collects @item's look and keeps the item in the pack (the test owns the ref) */
static void
own(
	Tm     *t,
	LfItem *item
){
	lf_item_collection_add(pack_of(t), item);
}

static void
test_rules(
	Tm            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) steel = NULL;
	g_autoptr(LfItem) leather = NULL;
	g_autoptr(LfItem) daedric = NULL;
	g_autoptr(LfItem) chain = NULL;
	g_autoptr(LfItem) iron = NULL;
	g_autoptr(LfItem) boots = NULL;
	g_autoptr(LfItem) helm = NULL;
	g_autoptr(LfItem) pauldron = NULL;
	g_autoptr(LfItem) longsword = NULL;
	g_autoptr(LfItem) katana = NULL;
	g_autoptr(LfItem) claymore = NULL;
	g_autoptr(LfItem) buckler = NULL;
	g_autoptr(LfItem) kite = NULL;
	g_autoptr(LfItem) short_bow = NULL;
	g_autoptr(LfItem) long_bow = NULL;
	g_autoptr(LfItem) arrow = NULL;
	g_autoptr(LfItem) hat = NULL;
	g_autoptr(LfItem) other_hat = NULL;
	g_autofree gchar *daedric_id = NULL;
	g_autofree gchar *chain_id = NULL;
	g_autofree gchar *iron_id = NULL;
	g_autofree gchar *boots_id = NULL;
	g_autofree gchar *katana_id = NULL;
	g_autofree gchar *claymore_id = NULL;
	g_autofree gchar *kite_id = NULL;
	g_autofree gchar *long_bow_id = NULL;
	g_autofree gchar *other_hat_id = NULL;
	g_autofree gchar *steel_id = NULL;

	(void)data;
	steel = make_armor(t, ARMOR_CUIRASS, PLATE_STEEL);
	leather = make_armor(t, ARMOR_CUIRASS, LF_ITEM_ARMOR_LEATHER);
	daedric = make_armor(t, ARMOR_CUIRASS, PLATE_DAEDRIC);
	chain = make_armor(t, ARMOR_CUIRASS, LF_ITEM_ARMOR_CHAIN);
	iron = make_armor(t, ARMOR_CUIRASS, PLATE_IRON);
	boots = make_armor(t, ARMOR_BOOTS, PLATE_DAEDRIC);
	helm = make_armor(t, ARMOR_HELM, PLATE_STEEL);
	pauldron = make_armor(t, ARMOR_LEFT_PAULDRON, PLATE_STEEL);
	steel_id = id_of(steel);
	daedric_id = id_of(daedric);
	chain_id = id_of(chain);
	iron_id = id_of(iron);
	boots_id = id_of(boots);
	/* carried: the steel cuirass, the helm, the pauldron; collected: daedric, chain, boots (not iron) */
	own(t, steel);
	own(t, leather);
	own(t, helm);
	own(t, pauldron);
	own(t, daedric);
	own(t, chain);
	own(t, boots);
	g_assert_false(lf_transmog_is_collected(t->transmog, iron_id));

	/* --- armour keeps to its weight --- */
	g_assert_true(lf_transmog_can_apply(t->transmog, steel, daedric_id, &error));
	g_assert_no_error(error);
	g_assert_false(lf_transmog_can_apply(t->transmog, steel, chain_id, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_nonnull(strstr(error->message, "kind"));
	g_clear_error(&error);
	g_assert_false(lf_transmog_can_apply(t->transmog, leather, daedric_id, &error));
	g_clear_error(&error);
	g_assert_true(lf_transmog_can_apply(t->transmog, chain, chain_id, NULL) == FALSE);   /* its own look */
	{
		g_autoptr(LfItem) chain2 = NULL;

		chain2 = make_armor(t, ARMOR_CUIRASS, LF_ITEM_ARMOR_CHAIN);
		own(t, chain2);
		g_assert_false(lf_transmog_can_apply(t->transmog, leather, chain_id, NULL));
	}
	/* an uncollected look */
	g_assert_false(lf_transmog_can_apply(t->transmog, steel, iron_id, &error));
	g_assert_nonnull(strstr(error->message, "not collected"));
	g_clear_error(&error);
	/* another slot */
	g_assert_false(lf_transmog_can_apply(t->transmog, steel, boots_id, &error));
	g_assert_nonnull(strstr(error->message, "slot"));
	g_clear_error(&error);
	/* a look the tables do not know */
	g_assert_false(lf_transmog_can_apply(t->transmog, steel, "g2.t102.m9999.vx", &error));
	g_clear_error(&error);
	g_assert_false(lf_transmog_can_apply(t->transmog, steel, "banana", &error));
	g_clear_error(&error);

	/* --- hidden looks: their slots only --- */
	g_assert_true(lf_transmog_can_apply(t->transmog, helm, LF_TRANSMOG_HIDDEN_HEAD, &error));
	g_assert_no_error(error);
	g_assert_false(lf_transmog_can_apply(t->transmog, steel, LF_TRANSMOG_HIDDEN_HEAD, &error));
	g_clear_error(&error);
	g_assert_true(lf_transmog_can_apply(t->transmog, pauldron, LF_TRANSMOG_HIDDEN_SHOULDERS, NULL));
	g_assert_false(lf_transmog_can_apply(t->transmog, pauldron, LF_TRANSMOG_HIDDEN_CLOAK, NULL));
	g_assert_true(lf_transmog_is_collected(t->transmog, LF_TRANSMOG_HIDDEN_CLOAK));

	/* --- weapons: the same type in the same number of hands --- */
	longsword = make_weapon(t, 7, 2);
	katana = make_weapon(t, WEAPON_KATANA, 5);
	claymore = make_weapon(t, WEAPON_CLAYMORE, 5);
	katana_id = id_of(katana);
	claymore_id = id_of(claymore);
	own(t, longsword);
	own(t, katana);
	own(t, claymore);
	g_assert_true(lf_transmog_can_apply(t->transmog, longsword, katana_id, &error));
	g_assert_no_error(error);
	g_assert_false(lf_transmog_can_apply(t->transmog, longsword, claymore_id, &error));
	g_assert_nonnull(strstr(error->message, "kind"));
	g_clear_error(&error);
	g_assert_false(lf_transmog_can_apply(t->transmog, longsword, boots_id, NULL));

	/* --- shields to shields, bows to bows, never ammunition --- */
	buckler = make_armor(t, ARMOR_BUCKLER, PLATE_STEEL);
	kite = make_armor(t, ARMOR_KITE_SHIELD, PLATE_DAEDRIC);
	kite_id = id_of(kite);
	own(t, buckler);
	own(t, kite);
	g_assert_true(lf_transmog_can_apply(t->transmog, buckler, kite_id, NULL));
	g_assert_false(lf_transmog_can_apply(t->transmog, helm, kite_id, NULL));
	short_bow = make_weapon(t, WEAPON_SHORT_BOW, 0);
	long_bow = make_weapon(t, WEAPON_LONG_BOW, 3);
	long_bow_id = id_of(long_bow);
	own(t, short_bow);
	own(t, long_bow);
	g_assert_true(lf_transmog_can_apply(t->transmog, short_bow, long_bow_id, NULL));
	g_assert_false(lf_transmog_can_apply(t->transmog, longsword, long_bow_id, NULL));
	arrow = make_weapon(t, WEAPON_ARROW, 0);
	g_assert_false(lf_transmog_can_apply(t->transmog, arrow, long_bow_id, &error));
	g_assert_nonnull(strstr(error->message, "cannot"));
	g_clear_error(&error);

	/* --- clothing: a hat to a hat --- */
	hat = find_clothing(t, LF_EQUIP_SLOT_HEAD, -1);
	if (hat != NULL) {
		other_hat = find_clothing(t, LF_EQUIP_SLOT_HEAD, lf_item_get_template_index(hat));
		own(t, hat);
		if (other_hat != NULL) {
			other_hat_id = id_of(other_hat);
			own(t, other_hat);
			g_assert_true(lf_transmog_can_apply(t->transmog, hat, other_hat_id, NULL));
			g_assert_false(lf_transmog_can_apply(t->transmog, helm, other_hat_id, NULL));
			g_assert_false(lf_transmog_can_apply(t->transmog, hat, daedric_id, NULL));
		}
	}
}

static void
test_cost_and_apply(
	Tm            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) steel = NULL;
	g_autoptr(LfItem) daedric = NULL;
	g_autoptr(LfItem) stranger = NULL;
	g_autofree gchar *daedric_id = NULL;
	g_autofree gchar *steel_id = NULL;
	g_autoptr(GPtrArray) candidates = NULL;
	gint armor_before;
	gint value_before;
	gint condition_before;
	gint cost;
	gint expected;

	(void)data;
	steel = make_armor(t, ARMOR_CUIRASS, PLATE_STEEL);
	daedric = make_armor(t, ARMOR_CUIRASS, PLATE_DAEDRIC);
	steel_id = id_of(steel);
	daedric_id = id_of(daedric);
	own(t, steel);
	own(t, daedric);
	armor_before = lf_item_get_armor_value(steel);
	value_before = lf_item_get_value(steel);
	condition_before = lf_item_get_condition(steel);

	/* --- the cost: a tenth of the value, five gold at least; its own look is free --- */
	expected = MAX(5, lf_item_get_base_value(steel) * 10 / 100);
	cost = lf_transmog_get_cost(t->transmog, steel, daedric_id);
	g_assert_cmpint(cost, ==, expected);
	g_assert_cmpint(lf_transmog_get_cost(t->transmog, steel, NULL), ==, 0);
	g_assert_cmpint(lf_transmog_get_cost(t->transmog, steel, steel_id), ==, 0);
	g_object_set(t->world.config, "transmog-cost-percent", 0, NULL);
	g_assert_cmpint(lf_transmog_get_cost(t->transmog, steel, daedric_id), ==, 0);
	g_object_set(t->world.config, "transmog-cost-percent", 1000, NULL);
	g_assert_cmpint(lf_transmog_get_cost(t->transmog, steel, daedric_id), ==, MAX(5, lf_item_get_base_value(steel) * 10));
	g_object_set(t->world.config, "transmog-cost-percent", 1, NULL);
	g_assert_cmpint(lf_transmog_get_cost(t->transmog, steel, daedric_id), ==, MAX(5, lf_item_get_base_value(steel) / 100));
	g_object_set(t->world.config, "transmog-cost-percent", 10, NULL);

	/* --- the gold falls short: nothing changes --- */
	lf_entity_set_gold(LF_ENTITY(t->player), cost - 1);
	g_assert_false(lf_transmog_apply(t->transmog, steel, daedric_id, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_nonnull(strstr(error->message, "gold"));
	g_clear_error(&error);
	g_assert_null(lf_item_get_look(steel));
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, cost - 1);
	g_assert_cmpuint(t->applied, ==, 0);

	/* --- enough: paid, the look is stored, the stats are not touched --- */
	lf_entity_set_gold(LF_ENTITY(t->player), cost + 17);
	g_assert_true(lf_transmog_apply(t->transmog, steel, daedric_id, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, 17);
	g_assert_cmpstr(lf_item_get_look(steel), ==, daedric_id);
	g_assert_cmpint(lf_item_get_armor_value(steel), ==, armor_before);
	g_assert_cmpint(lf_item_get_value(steel), ==, value_before);
	g_assert_cmpint(lf_item_get_condition(steel), ==, condition_before);
	g_assert_cmpint(lf_item_get_material(steel), ==, PLATE_STEEL);
	g_assert_cmpuint(t->applied, ==, 1);
	g_assert_cmpstr(t->last_look, ==, daedric_id);
	g_assert_cmpint(t->last_cost, ==, cost);
	/* the achievement that counts transmog-applied */
	{
		LfAchievements *achievements;
		LrgAchievement *new_look;

		achievements = lf_achievements_get_for_session(t->session);
		g_assert_nonnull(achievements);
		new_look = lf_achievements_get(achievements, "new-look");
		g_assert_nonnull(new_look);
		g_assert_true(lrg_achievement_is_unlocked(new_look));
	}
	/* its own appearance id is the steel one still */
	{
		g_autofree gchar *own_id = id_of(steel);

		g_assert_cmpstr(own_id, ==, steel_id);
	}
	/* already showing it */
	g_assert_false(lf_transmog_apply(t->transmog, steel, daedric_id, &error));
	g_clear_error(&error);

	/* --- the candidates leave out what it shows and its own --- */
	candidates = lf_transmog_list_for_item(t->transmog, steel);
	{
		guint i;
		gboolean hidden;

		hidden = FALSE;
		for (i = 0; i < candidates->len; i++) {
			const gchar *id;

			id = lf_appearance_get_id((LfAppearance *)g_ptr_array_index(candidates, i));
			g_assert_cmpstr(id, !=, daedric_id);
			g_assert_cmpstr(id, !=, steel_id);
			if (lf_transmog_is_hidden_id(id))
				hidden = TRUE;
		}
		/* a cuirass fits no hidden look */
		g_assert_false(hidden);
	}

	/* --- back to its own: free, with no gold at all --- */
	lf_entity_set_gold(LF_ENTITY(t->player), 0);
	g_assert_true(lf_transmog_apply(t->transmog, steel, NULL, &error));
	g_assert_no_error(error);
	g_assert_null(lf_item_get_look(steel));
	g_assert_cmpuint(t->applied, ==, 2);
	g_assert_cmpstr(t->last_look, ==, "");
	g_assert_cmpint(t->last_cost, ==, 0);
	g_assert_false(lf_transmog_apply(t->transmog, steel, NULL, &error));
	g_clear_error(&error);

	/* --- free with transmog.cost-percent 0 --- */
	g_object_set(t->world.config, "transmog-cost-percent", 0, NULL);
	g_assert_true(lf_transmog_apply(t->transmog, steel, daedric_id, &error));
	g_assert_no_error(error);
	g_object_set(t->world.config, "transmog-cost-percent", 10, NULL);

	/* --- only what is carried can change --- */
	stranger = make_armor(t, ARMOR_CUIRASS, PLATE_IRON);
	lf_entity_set_gold(LF_ENTITY(t->player), 5000);
	g_assert_false(lf_transmog_apply(t->transmog, stranger, daedric_id, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, 5000);
}

static void
test_visual(
	Tm            *t,
	gconstpointer  data
){
	g_autoptr(LfItem) steel = NULL;
	g_autoptr(LfItem) daedric = NULL;
	g_autoptr(LfItem) helm = NULL;
	g_autofree gchar *daedric_id = NULL;
	g_autoptr(GError) error = NULL;
	LfItem *shown;
	gint archive;
	gint record;
	gint own_archive;
	gint own_record;

	(void)data;
	steel = make_armor(t, ARMOR_CUIRASS, PLATE_STEEL);
	daedric = make_armor(t, ARMOR_CUIRASS, PLATE_DAEDRIC);
	helm = make_armor(t, ARMOR_HELM, PLATE_STEEL);
	daedric_id = id_of(daedric);
	own(t, steel);
	own(t, daedric);
	own(t, helm);
	lf_entity_set_gold(LF_ENTITY(t->player), 10000);

	/* nothing changed: the item itself */
	g_assert_true(lf_transmog_visual_item(t->world.config, steel) == steel);
	g_assert_true(lf_transmog_visual_item(NULL, steel) == steel);
	g_assert_false(lf_transmog_is_hidden_item(t->world.config, steel));

	/* transmogrified: a stand-in with the look's template and material, cached */
	g_assert_true(lf_transmog_apply(t->transmog, steel, daedric_id, &error));
	g_assert_no_error(error);
	shown = lf_transmog_visual_item(t->world.config, steel);
	g_assert_true(shown != steel);
	g_assert_cmpint(lf_item_get_template_index(shown), ==, lf_item_get_template_index(daedric));
	g_assert_cmpint(lf_item_get_material(shown), ==, PLATE_DAEDRIC);
	g_assert_true(lf_transmog_visual_item(t->world.config, steel) == shown);
	lf_item_get_inventory_texture(shown, &archive, &record);
	lf_item_get_inventory_texture(daedric, &own_archive, &own_record);
	g_assert_cmpint(archive, ==, own_archive);
	g_assert_cmpint(record, ==, own_record);
	/* the real item's material and stats stay */
	g_assert_cmpint(lf_item_get_material(steel), ==, PLATE_STEEL);

	/* a changed look rebuilds the stand-in */
	g_assert_true(lf_transmog_apply(t->transmog, steel, NULL, &error));
	g_assert_true(lf_transmog_visual_item(t->world.config, steel) == steel);

	/* hidden: not drawn */
	g_assert_true(lf_transmog_apply(t->transmog, helm, LF_TRANSMOG_HIDDEN_HEAD, &error));
	g_assert_no_error(error);
	g_assert_true(lf_transmog_is_hidden_item(t->world.config, helm));
	g_assert_true(lf_transmog_visual_item(t->world.config, helm) == helm);

	/* a look that does not fit (an edited save, a removed template): the item's own */
	lf_item_set_look(steel, "g2.t102.m9999.v0");
	g_assert_true(lf_transmog_visual_item(t->world.config, steel) == steel);
	lf_item_set_look(steel, "g2.t107.m513.v0");   /* a helm's look on a cuirass */
	g_assert_true(lf_transmog_visual_item(t->world.config, steel) == steel);
	lf_item_set_look(steel, LF_TRANSMOG_HIDDEN_HEAD);
	g_assert_false(lf_transmog_is_hidden_item(t->world.config, steel));
	lf_item_set_look(steel, "");
	g_assert_null(lf_item_get_look(steel));

	/* items with different looks never stack */
	{
		g_autoptr(LfItem) a = NULL;
		g_autoptr(LfItem) b = NULL;

		a = make_armor(t, ARMOR_CUIRASS, PLATE_IRON);
		b = make_armor(t, ARMOR_CUIRASS, PLATE_IRON);
		lf_item_set_look(a, daedric_id);
		g_assert_false(lf_item_is_stackable_with(a, b));
	}
}

/* ------------------------------------------------------------------ */
/* outfits                                                             */
/* ------------------------------------------------------------------ */

static void
test_outfits(
	Tm            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) steel = NULL;
	g_autoptr(LfItem) daedric = NULL;
	g_autoptr(LfItem) helm = NULL;
	g_autoptr(LfItem) mithril_helm = NULL;
	g_autofree gchar *daedric_id = NULL;
	g_autofree gchar *mithril_id = NULL;
	g_auto(GStrv) names = NULL;
	LfEquipTable *equipment;
	guint applied;
	guint skipped;
	guint i;

	(void)data;
	equipment = lf_entity_get_equipment(LF_ENTITY(t->player));
	/* a bare character: nothing worn that can be saved */
	for (i = 0; i < LF_EQUIP_SLOT_COUNT; i++) {
		LfItem *worn;

		worn = lf_equip_table_get_item(equipment, (LfEquipSlot)i);
		if (worn != NULL)
			lf_equip_table_unequip(equipment, worn);
	}
	g_assert_false(lf_transmog_save_outfit(t->transmog, "Empty", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	steel = make_armor(t, ARMOR_CUIRASS, PLATE_STEEL);
	daedric = make_armor(t, ARMOR_CUIRASS, PLATE_DAEDRIC);
	helm = make_armor(t, ARMOR_HELM, PLATE_STEEL);
	mithril_helm = make_armor(t, ARMOR_HELM, LF_ITEM_ARMOR_PLATE_BASE + 5);
	daedric_id = id_of(daedric);
	mithril_id = id_of(mithril_helm);
	own(t, steel);
	own(t, daedric);
	own(t, helm);
	own(t, mithril_helm);
	g_assert_cmpint(lf_equip_table_equip(equipment, steel, NULL), !=, LF_EQUIP_SLOT_NONE);
	g_assert_cmpint(lf_equip_table_equip(equipment, helm, NULL), !=, LF_EQUIP_SLOT_NONE);
	lf_entity_set_gold(LF_ENTITY(t->player), 100000);

	/* dressed up, saved as "Parade" */
	g_assert_true(lf_transmog_apply(t->transmog, steel, daedric_id, &error));
	g_assert_true(lf_transmog_apply(t->transmog, helm, mithril_id, &error));
	g_assert_no_error(error);
	g_assert_true(lf_transmog_save_outfit(t->transmog, "Parade", &error));
	g_assert_no_error(error);
	names = lf_transmog_list_outfits(t->transmog);
	g_assert_cmpuint(g_strv_length(names), ==, 1);
	g_assert_cmpstr(names[0], ==, "Parade");

	/* undressed, the outfit puts both looks back for both costs */
	g_assert_true(lf_transmog_apply(t->transmog, steel, NULL, &error));
	g_assert_true(lf_transmog_apply(t->transmog, helm, NULL, &error));
	{
		gint gold;
		gint cost;

		gold = 100000;
		lf_entity_set_gold(LF_ENTITY(t->player), gold);
		cost = lf_transmog_get_cost(t->transmog, steel, daedric_id) + lf_transmog_get_cost(t->transmog, helm, mithril_id);
		g_assert_true(lf_transmog_apply_outfit(t->transmog, "Parade", &applied, &skipped, &error));
		g_assert_no_error(error);
		g_assert_cmpuint(applied, ==, 2);
		g_assert_cmpuint(skipped, ==, 0);
		g_assert_cmpstr(lf_item_get_look(steel), ==, daedric_id);
		g_assert_cmpstr(lf_item_get_look(helm), ==, mithril_id);
		g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, gold - cost);
		/* already worn: neither cost nor skip */
		g_assert_true(lf_transmog_apply_outfit(t->transmog, "Parade", &applied, &skipped, &error));
		g_assert_cmpuint(applied, ==, 0);
		g_assert_cmpuint(skipped, ==, 0);
		g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, gold - cost);
	}

	/* the gold falls short: all or nothing */
	g_assert_true(lf_transmog_apply(t->transmog, steel, NULL, &error));
	g_assert_true(lf_transmog_apply(t->transmog, helm, NULL, &error));
	lf_entity_set_gold(LF_ENTITY(t->player), lf_transmog_get_cost(t->transmog, steel, daedric_id));
	g_assert_false(lf_transmog_apply_outfit(t->transmog, "Parade", &applied, &skipped, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_null(lf_item_get_look(steel));
	g_assert_null(lf_item_get_look(helm));

	/* a slot whose item is gone is skipped */
	lf_entity_set_gold(LF_ENTITY(t->player), 100000);
	g_assert_true(lf_equip_table_unequip(equipment, helm));
	g_assert_true(lf_transmog_apply_outfit(t->transmog, "Parade", &applied, &skipped, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(applied, ==, 1);
	g_assert_cmpuint(skipped, ==, 1);

	/* unknown outfit, names, replacing, removing */
	g_assert_false(lf_transmog_apply_outfit(t->transmog, "Nope", NULL, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(lf_transmog_save_outfit(t->transmog, "", &error));
	g_clear_error(&error);
	g_assert_false(lf_transmog_save_outfit(t->transmog, "0123456789012345678901234567890123456789", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_transmog_save_outfit(t->transmog, "Parade", &error));
	g_strfreev(names);
	names = lf_transmog_list_outfits(t->transmog);
	g_assert_cmpuint(g_strv_length(names), ==, 1);
	for (i = 1; i < LF_TRANSMOG_MAX_OUTFITS; i++) {
		g_autofree gchar *name = g_strdup_printf("Set %u", i);

		g_assert_true(lf_transmog_save_outfit(t->transmog, name, &error));
	}
	g_assert_false(lf_transmog_save_outfit(t->transmog, "One too many", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_transmog_remove_outfit(t->transmog, "Set 1"));
	g_assert_false(lf_transmog_remove_outfit(t->transmog, "Set 1"));
	g_assert_true(lf_transmog_save_outfit(t->transmog, "One more", &error));
}

/* ------------------------------------------------------------------ */
/* saved forms                                                         */
/* ------------------------------------------------------------------ */

static void
test_item_state(
	Tm            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) steel = NULL;
	g_autoptr(LfItem) back = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) old = NULL;
	GVariantDict dict;
	guint32 version;
	const gchar *look;

	(void)data;
	steel = make_armor(t, ARMOR_CUIRASS, PLATE_STEEL);

	/* no look: no key, layout 3 */
	state = lf_item_save_state(steel);
	g_assert_true(g_variant_lookup(state, "version", "u", &version));
	g_assert_cmpuint(version, ==, 3);
	g_assert_cmpuint((guint)LF_ITEM_STATE_VERSION, ==, 3);
	g_assert_false(g_variant_lookup(state, "look", "&s", &look));

	/* a look survives */
	lf_item_set_look(steel, "g2.t102.m521.v0");
	g_variant_unref(g_steal_pointer(&state));
	state = lf_item_save_state(steel);
	g_assert_true(g_variant_lookup(state, "look", "&s", &look));
	g_assert_cmpstr(look, ==, "g2.t102.m521.v0");
	back = lf_item_new_from_state(templates_of(t), state, &error);
	g_assert_no_error(error);
	g_assert_nonnull(back);
	g_assert_cmpstr(lf_item_get_look(back), ==, "g2.t102.m521.v0");
	g_assert_cmpuint(lf_item_get_uid(back), ==, lf_item_get_uid(steel));

	/* a layout 2 state (no look) loads without one */
	g_variant_dict_init(&dict, state);
	g_variant_dict_remove(&dict, "look");
	g_variant_dict_insert(&dict, "version", "u", 2u);
	old = g_variant_ref_sink(g_variant_dict_end(&dict));
	g_clear_object(&back);
	back = lf_item_new_from_state(templates_of(t), old, &error);
	g_assert_no_error(error);
	g_assert_nonnull(back);
	g_assert_null(lf_item_get_look(back));

	/* layout 4 is a later release's */
	{
		g_autoptr(GVariant) newer = NULL;

		g_variant_dict_init(&dict, state);
		g_variant_dict_insert(&dict, "version", "u", 4u);
		newer = g_variant_ref_sink(g_variant_dict_end(&dict));
		g_clear_object(&back);
		back = lf_item_new_from_state(templates_of(t), newer, &error);
		g_assert_null(back);
		g_assert_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE);
	}
}

static void
test_state(
	Tm            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) before = NULL;
	g_autoptr(LfItem) cuirass = NULL;
	g_autoptr(LfItem) boots = NULL;
	g_autofree gchar *cuirass_id = NULL;
	g_autofree gchar *boots_id = NULL;
	g_autoptr(LfAppearance) row = NULL;
	g_auto(GStrv) names = NULL;

	(void)data;
	cuirass = make_armor(t, ARMOR_CUIRASS, PLATE_DAEDRIC);
	boots = make_armor(t, ARMOR_BOOTS, LF_ITEM_ARMOR_CHAIN);
	cuirass_id = id_of(cuirass);
	boots_id = id_of(boots);
	lf_item_set_tier(cuirass, LF_ITEM_TIER_LEGENDARY);
	own(t, cuirass);
	own(t, boots);
	lf_entity_set_gold(LF_ENTITY(t->player), 1000);
	g_assert_true(lf_equip_table_equip(lf_entity_get_equipment(LF_ENTITY(t->player)), boots, NULL) !=
	              LF_EQUIP_SLOT_NONE);
	g_assert_true(lf_transmog_set_favorite(t->transmog, cuirass_id, TRUE));
	g_assert_true(lf_transmog_save_outfit(t->transmog, "Walking", &error));
	g_assert_no_error(error);

	/* the state: version, collection, tiers, outfits */
	state = lf_transmog_save_state(t->transmog);
	g_assert_nonnull(state);
	g_assert_true(g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT));
	{
		guint32 version;

		g_assert_true(g_variant_lookup(state, "version", "u", &version));
		g_assert_cmpuint(version, ==, LF_TRANSMOG_STATE_VERSION);
	}

	/* a new character forgets it, the state brings it back */
	lf_transmog_reset_character(t->transmog);
	g_assert_cmpuint(lf_transmog_get_count(t->transmog), ==, 0);
	g_assert_cmpuint(g_strv_length(names = lf_transmog_list_outfits(t->transmog)), ==, 0);
	g_clear_pointer(&names, g_strfreev);
	g_assert_true(lf_transmog_restore_state(t->transmog, state, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_transmog_get_count(t->transmog), ==, 2);
	g_assert_true(lf_transmog_is_collected(t->transmog, cuirass_id));
	g_assert_true(lf_transmog_is_collected(t->transmog, boots_id));
	g_assert_cmpuint(lf_transmog_get_tier_count(t->transmog, LF_ITEM_TIER_LEGENDARY), ==, 1);
	row = lf_transmog_get_appearance(t->transmog, cuirass_id);
	g_assert_true(lf_appearance_is_favorite(row));
	names = lf_transmog_list_outfits(t->transmog);
	g_assert_cmpuint(g_strv_length(names), ==, 1);
	g_assert_cmpstr(names[0], ==, "Walking");
	/* the outfit still works */
	g_assert_true(lf_transmog_apply_outfit(t->transmog, "Walking", NULL, NULL, &error));
	g_assert_no_error(error);

	/* --- failures change nothing --- */
	before = lf_transmog_save_state(t->transmog);
	{
		g_autoptr(GVariant) bad = NULL;
		g_autoptr(GVariant) newer = NULL;
		g_autoptr(GVariant) partial = NULL;
		GVariantDict dict;

		bad = g_variant_ref_sink(g_variant_new_string("nope"));
		g_assert_false(lf_transmog_restore_state(t->transmog, bad, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);

		g_variant_dict_init(&dict, state);
		g_variant_dict_insert(&dict, "version", "u", LF_TRANSMOG_STATE_VERSION + 1);
		newer = g_variant_ref_sink(g_variant_dict_end(&dict));
		g_assert_false(lf_transmog_restore_state(t->transmog, newer, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_UNKNOWN_VERSION);
		g_clear_error(&error);

		g_variant_dict_init(&dict, state);
		g_variant_dict_remove(&dict, "outfits");
		partial = g_variant_ref_sink(g_variant_dict_end(&dict));
		g_assert_false(lf_transmog_restore_state(t->transmog, partial, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);

		g_variant_dict_init(&dict, state);
		g_variant_dict_insert_value(&dict, "collection", g_variant_new("(a(usb)a(us))", NULL, NULL));
		g_variant_dict_remove(&dict, "version");
		g_clear_pointer(&partial, g_variant_unref);
		partial = g_variant_ref_sink(g_variant_dict_end(&dict));
		g_assert_false(lf_transmog_restore_state(t->transmog, partial, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
	}
	{
		g_autoptr(GVariant) after = NULL;

		after = lf_transmog_save_state(t->transmog);
		g_assert_true(g_variant_equal(before, after));
	}
}

/* a real save and load: the section, the items' looks, the account */
static void
test_save_game(
	Tm            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) cuirass = NULL;
	g_autoptr(LfItem) daedric = NULL;
	g_autofree gchar *daedric_id = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	guint64 uid;

	(void)data;
	cuirass = make_armor(t, ARMOR_CUIRASS, PLATE_STEEL);
	daedric = make_armor(t, ARMOR_CUIRASS, PLATE_DAEDRIC);
	daedric_id = id_of(daedric);
	uid = lf_item_get_uid(cuirass);
	own(t, cuirass);
	own(t, daedric);
	lf_entity_set_gold(LF_ENTITY(t->player), 1000);
	g_assert_cmpint(lf_equip_table_equip(lf_entity_get_equipment(LF_ENTITY(t->player)), cuirass, NULL), !=,
	                LF_EQUIP_SLOT_NONE);
	g_assert_true(lf_transmog_apply(t->transmog, cuirass, daedric_id, &error));
	g_assert_no_error(error);
	g_assert_true(lf_transmog_save_outfit(t->transmog, "Slot", &error));
	g_assert_cmpuint(lf_save_game_get_section_version(t->save, LF_TRANSMOG_SAVE_SECTION), ==, 1);
	g_assert_true(lf_save_game_save(t->save, "look", LF_SAVE_KIND_MANUAL, "Look", &error));
	g_assert_no_error(error);
	path = g_build_filename(t->dir, "look.yaml", NULL);
	g_assert_true(g_file_get_contents(path, &text, NULL, &error));
	g_assert_nonnull(strstr(text, "transmog"));
	/* the item's state carries the look (the YAML quotes and folds the text) */
	g_assert_nonnull(strstr(text, "look"));
	g_assert_nonnull(strstr(text, "g2.t102.m521.v0"));

	/* the collection dies with the character; the load brings the save's back */
	lf_transmog_reset_character(t->transmog);
	g_assert_cmpuint(lf_transmog_get_count(t->transmog), ==, 0);
	g_assert_true(lf_save_game_load(t->save, "look", &error));
	g_assert_no_error(error);
	t->player = lf_session_get_player(t->session);
	g_assert_true(lf_transmog_is_collected(t->transmog, daedric_id));
	{
		LfItem *loaded;
		g_auto(GStrv) names = NULL;

		loaded = lf_item_collection_find(pack_of(t), uid);
		g_assert_nonnull(loaded);
		g_assert_cmpstr(lf_item_get_look(loaded), ==, daedric_id);
		g_assert_cmpint(lf_item_get_material(loaded), ==, PLATE_STEEL);
		names = lf_transmog_list_outfits(t->transmog);
		g_assert_cmpuint(g_strv_length(names), ==, 1);
		g_assert_cmpstr(names[0], ==, "Slot");
	}

	/* a save of before the section: an empty collection that then holds the pack's pieces */
	{
		g_autoptr(GVariant) none = NULL;

		lf_transmog_reset_character(t->transmog);
		g_assert_cmpuint(lf_transmog_get_count(t->transmog), ==, 0);
		lf_transmog_sync(t->transmog);
		g_assert_true(lf_transmog_is_collected(t->transmog, daedric_id));
		none = NULL;
	}
}

static void
test_account(
	Tm            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) cuirass = NULL;
	g_autoptr(LfItem) boots = NULL;
	g_autofree gchar *cuirass_id = NULL;
	g_autofree gchar *boots_id = NULL;
	g_autofree gchar *file = NULL;
	g_autofree gchar *text = NULL;
	g_autoptr(GVariant) state = NULL;

	(void)data;
	file = g_build_filename(g_get_user_data_dir(), "profile", "appearances.yaml", NULL);
	lf_transmog_set_account_file(t->transmog, file);
	g_assert_cmpstr(lf_transmog_get_account_file(t->transmog), ==, file);
	/* no file yet: nothing to fold in */
	g_assert_true(lf_transmog_load_account(t->transmog, &error));
	g_assert_no_error(error);

	/* a collection is written as it grows */
	cuirass = make_armor(t, ARMOR_CUIRASS, PLATE_DAEDRIC);
	boots = make_armor(t, ARMOR_BOOTS, PLATE_IRON);
	cuirass_id = id_of(cuirass);
	boots_id = id_of(boots);
	lf_item_set_tier(cuirass, LF_ITEM_TIER_EPIC);
	own(t, cuirass);
	own(t, boots);
	g_assert_true(g_file_get_contents(file, &text, NULL, &error));
	g_assert_no_error(error);
	g_assert_nonnull(strstr(text, cuirass_id));
	g_assert_nonnull(strstr(text, boots_id));
	g_assert_nonnull(strstr(text, "version: 1"));

	/* another character of the profile starts with it, tiers included */
	state = lf_transmog_save_state(t->transmog);
	lf_transmog_reset_character(t->transmog);
	g_assert_cmpuint(lf_transmog_get_count(t->transmog), ==, 2);
	g_assert_true(lf_transmog_is_collected(t->transmog, boots_id));
	g_assert_cmpuint(lf_transmog_get_tier_count(t->transmog, LF_ITEM_TIER_EPIC), ==, 1);

	/* a save with less than the account has gets the account folded in */
	{
		GVariantDict dict;
		g_autoptr(GVariant) smaller = NULL;

		g_variant_dict_init(&dict, state);
		g_variant_dict_insert_value(&dict, "collection", g_variant_new("(a(usb)a(us))", NULL, NULL));
		g_variant_dict_insert_value(&dict, "tiers", g_variant_new_array(G_VARIANT_TYPE("(su)"), NULL, 0));
		smaller = g_variant_ref_sink(g_variant_dict_end(&dict));
		g_assert_true(lf_transmog_restore_state(t->transmog, smaller, &error));
		g_assert_no_error(error);
		g_assert_cmpuint(lf_transmog_get_count(t->transmog), ==, 2);
	}

	/* a broken file fails and changes nothing; a newer one is refused by version */
	g_assert_true(g_file_set_contents(file, "version: 1\nappearances: [ { tier: 1 } ]\n", -1, &error));
	g_assert_false(lf_transmog_load_account(t->transmog, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_true(g_file_set_contents(file, "version: 9\nappearances: []\n", -1, &error));
	g_assert_false(lf_transmog_load_account(t->transmog, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNKNOWN_VERSION);
	g_clear_error(&error);
	g_assert_true(g_file_set_contents(file, "- not\n- a mapping\n", -1, &error));
	g_assert_false(lf_transmog_load_account(t->transmog, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpuint(lf_transmog_get_count(t->transmog), ==, 2);
	/* an empty file is an empty account */
	g_assert_true(g_file_set_contents(file, "", -1, &error));
	g_assert_true(lf_transmog_load_account(t->transmog, &error));
	g_assert_no_error(error);
}

/* ------------------------------------------------------------------ */
/* a shop: buy, sell unworn                                            */
/* ------------------------------------------------------------------ */

typedef struct {
	LfTsWorld   world;
	LfSession  *session;
	LfPlayer   *player;      /* borrowed */
	LfEconomy  *economy;     /* borrowed */
	LfTransmog *transmog;    /* borrowed */
} Shop;

static void
shop_setup(
	Shop          *t,
	gconstpointer  data
){
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(GError) error = NULL;
	GPtrArray *classes;
	LfCareer *career;
	LfWorld *world;
	LfArrivalPoint arrival;

	(void)data;
	lf_ts_world_setup(&t->world);
	g_free(lf_tl_make_spaces_world(t->world.root));
	lf_tm_add_m3_data(t->world.arena2);
	lf_tm6_add_m6_data(t->world.arena2);
	t->session = lf_ts_world_new_session(&t->world);
	classes = lf_session_get_classes(t->session);
	career = (LfCareer *)g_ptr_array_index(classes, LF_TM_QUICK_CLASS_INDEX);
	player = lf_player_new_quick("Trader", career, NULL, lf_session_get_random(t->session));
	lf_session_set_player(t->session, player);
	t->player = lf_session_get_player(t->session);
	lf_entity_set_gold(LF_ENTITY(t->player), 0);
	t->economy = lf_session_get_economy(t->session);
	t->transmog = lf_transmog_get_for_session(t->session);
	g_assert_nonnull(t->transmog);
	lf_transmog_set_account_file(t->transmog, NULL);
	/* the player was replaced: follow the new keeping, starting from nothing */
	lf_transmog_reset_character(t->transmog);
	lf_transmog_sync(t->transmog);
	lf_world_time_set(lf_session_get_world_time(t->session), 405, 5, 10, 12, 0, 0.0);
	lf_world_time_poll_changes(lf_session_get_world_time(t->session));
	lf_entity_set_skill(LF_ENTITY(t->player), LF_SKILL_MERCANTILE, 50);
	lf_entity_set_permanent_attribute(LF_ENTITY(t->player), LF_ATTRIBUTE_PERSONALITY, 50);
	world = lf_session_get_world(t->session);
	g_assert_true(lf_world_teleport_map_pixel(world, LF_TS_TOWN_X, LF_TS_TOWN_Y, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(t->session, arrival.position);
	lf_world_update(world, arrival.position, 0.0, NULL);
}

static void
shop_teardown(
	Shop          *t,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&t->session);
	lf_ts_world_teardown(&t->world);
}

static void
test_buy_then_sell(
	Shop          *t,
	gconstpointer  data
){
	g_autoptr(GPtrArray) basket = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *id = NULL;
	LfItemCollection *stock;
	LfItem *good;
	LfShop *shop;
	gint key;
	gint price;
	guint i;

	(void)data;
	key = lf_tm6_add_building(t->session, LF_BUILDING_TYPE_ARMORER, 7, 7, 0, 10, 0, "Invented Armory");
	shop = lf_economy_get_shop(t->economy, key);
	g_assert_nonnull(shop);
	stock = lf_shop_get_stock(shop, t->session);
	good = NULL;
	for (i = 0; i < lf_item_collection_get_count(stock); i++) {
		LfItem *candidate;
		g_autofree gchar *candidate_id = NULL;

		candidate = lf_item_collection_get_item(stock, i);
		candidate_id = lf_transmog_get_appearance_id(candidate);
		if (candidate_id != NULL) {
			good = candidate;
			break;
		}
	}
	g_assert_nonnull(good);
	id = id_of(good);
	g_assert_false(lf_transmog_is_collected(t->transmog, id));
	g_assert_cmpuint(lf_transmog_get_count(t->transmog), ==, 0);

	/* --- bought: collected --- */
	basket = g_ptr_array_new();
	g_ptr_array_add(basket, good);
	price = lf_trade_get_total_price(t->session, basket, LF_TRADE_MODE_BUY, 10, 0);
	lf_entity_set_gold(LF_ENTITY(t->player), price + 5);
	g_assert_true(lf_shop_buy(shop, t->session, basket, &error));
	g_assert_no_error(error);
	g_assert_true(lf_item_collection_contains(lf_entity_get_items(LF_ENTITY(t->player)), good));
	g_assert_true(lf_transmog_is_collected(t->transmog, id));
	g_assert_cmpuint(lf_transmog_get_count(t->transmog), ==, 1);

	/* --- sold again without ever being worn: still collected --- */
	g_assert_true(lf_shop_accepts(shop, good));
	g_assert_true(lf_shop_sell(shop, t->session, basket, &error));
	g_assert_no_error(error);
	g_assert_false(lf_item_collection_contains(lf_entity_get_items(LF_ENTITY(t->player)), good));
	g_assert_true(lf_transmog_is_collected(t->transmog, id));
	g_assert_cmpuint(lf_transmog_get_count(t->transmog), ==, 1);
}

/* ------------------------------------------------------------------ */
/* windows                                                             */
/* ------------------------------------------------------------------ */

static void
click(
	LfUiManager *ui,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(ui, name);
	if (frame == NULL)
		g_error("no frame %s", name);
	g_assert_true(lf_ui_button_click(LF_UI_BUTTON(frame), 0));
}

static const gchar *
text_of(
	LfUiManager *ui,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(ui, name);
	g_assert_nonnull(frame);
	if (LF_IS_UI_BUTTON(frame))
		return lf_ui_button_get_text(LF_UI_BUTTON(frame));
	return lf_ui_font_string_get_text(LF_UI_FONT_STRING(frame));
}

static void
test_windows(
	Tm            *t,
	gconstpointer  data
){
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) steel = NULL;
	g_autoptr(LfItem) daedric = NULL;
	g_autoptr(LfItem) helm = NULL;
	g_autofree gchar *daedric_id = NULL;
	LfEquipTable *equipment;
	guint i;

	(void)data;
	ui = lf_ui_manager_new(t->world.config, t->world.hooks);
	g_assert_true(lf_ui_windows_install(ui, t->session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(ui, 320, 200);
	g_assert_nonnull(lf_ui_manager_get_frame(ui, LF_UI_COLLECTIONS_WINDOW_NAME));
	g_assert_nonnull(lf_ui_manager_get_frame(ui, LF_UI_TRANSMOG_WINDOW_NAME));

	equipment = lf_entity_get_equipment(LF_ENTITY(t->player));
	for (i = 0; i < LF_EQUIP_SLOT_COUNT; i++) {
		LfItem *worn;

		worn = lf_equip_table_get_item(equipment, (LfEquipSlot)i);
		if (worn != NULL)
			lf_equip_table_unequip(equipment, worn);
	}
	steel = make_armor(t, ARMOR_CUIRASS, PLATE_STEEL);
	daedric = make_armor(t, ARMOR_CUIRASS, PLATE_DAEDRIC);
	helm = make_armor(t, ARMOR_HELM, PLATE_STEEL);
	daedric_id = id_of(daedric);
	own(t, steel);
	own(t, daedric);
	own(t, helm);
	g_assert_cmpint(lf_equip_table_equip(equipment, steel, NULL), !=, LF_EQUIP_SLOT_NONE);
	g_assert_cmpint(lf_equip_table_equip(equipment, helm, NULL), !=, LF_EQUIP_SLOT_NONE);
	lf_entity_set_gold(LF_ENTITY(t->player), 1000);

	/* --- the collections window --- */
	g_assert_true(lf_ui_transmog_open_collections(ui));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_COLLECTIONS));
	lf_ui_transmog_collections_set(ui, LF_EQUIP_SLOT_CHEST_ARMOR, LF_APPEARANCE_FILTER_COLLECTED);
	g_assert_nonnull(strstr(lf_ui_transmog_get_line(ui, LF_UI_WINDOW_KIND_COLLECTIONS, "count", 0), "Collected 3 of"));
	g_assert_nonnull(strstr(lf_ui_transmog_get_line(ui, LF_UI_WINDOW_KIND_COLLECTIONS, "slot", 0), ": 2 / "));
	g_assert_nonnull(strstr(lf_ui_transmog_get_line(ui, LF_UI_WINDOW_KIND_COLLECTIONS, "row", 0), "[x]"));
	g_assert_nonnull(lf_ui_transmog_get_line(ui, LF_UI_WINDOW_KIND_COLLECTIONS, "row", 1));
	g_assert_null(lf_ui_transmog_get_line(ui, LF_UI_WINDOW_KIND_COLLECTIONS, "row", 2));
	/* the filter button cycles; Missing lists what is not collected */
	lf_ui_transmog_collections_set(ui, LF_EQUIP_SLOT_CHEST_ARMOR, LF_APPEARANCE_FILTER_UNCOLLECTED);
	g_assert_nonnull(strstr(lf_ui_transmog_get_line(ui, LF_UI_WINDOW_KIND_COLLECTIONS, "row", 0), "[ ]"));
	g_assert_cmpstr(text_of(ui, "CollectionsWindowFilter"), ==, "Missing");
	click(ui, "CollectionsWindowFilter");
	g_assert_cmpstr(text_of(ui, "CollectionsWindowFilter"), ==, "All");
	click(ui, "CollectionsWindowSlotNext");
	g_assert_nonnull(strstr(lf_ui_transmog_get_line(ui, LF_UI_WINDOW_KIND_COLLECTIONS, "slot", 0), ": 0 / "));
	click(ui, "CollectionsWindowSlotPrev");
	/* picking a row previews it on the doll; closing drops the preview */
	lf_ui_transmog_collections_set(ui, LF_EQUIP_SLOT_CHEST_ARMOR, LF_APPEARANCE_FILTER_COLLECTED);
	g_assert_true(lf_ui_transmog_collections_select(ui, 0));
	/* gaps: the picked look is the preview the weapon view and the Morrowind body read, in its slot only */
	g_assert_nonnull(lf_transmog_preview_get(LF_EQUIP_SLOT_CHEST_ARMOR));
	g_assert_null(lf_transmog_preview_get(LF_EQUIP_SLOT_RIGHT_HAND));
	g_assert_null(lf_transmog_preview_get(LF_EQUIP_SLOT_NONE));
	g_assert_nonnull(strstr(text_of(ui, "CollectionsWindowInfo"), "collected"));
	click(ui, "CollectionsWindowFavorite");
	g_assert_nonnull(strstr(lf_ui_transmog_get_line(ui, LF_UI_WINDOW_KIND_COLLECTIONS, "row", 0), "*"));
	g_assert_false(lf_ui_transmog_collections_select(ui, 9));
	click(ui, "CollectionsWindowClose");
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_COLLECTIONS));
	g_assert_null(lf_ui_transmog_get_line(ui, LF_UI_WINDOW_KIND_COLLECTIONS, "count", 0));
	g_assert_null(lf_transmog_preview_get(LF_EQUIP_SLOT_CHEST_ARMOR));    /* closing drops the preview */

	/* the action opens and closes it, unbound or not */
	g_assert_true(lf_ui_windows_handle_action(ui, "collections"));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_COLLECTIONS));
	g_assert_true(lf_ui_windows_handle_action(ui, "collections"));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_COLLECTIONS));

	/* --- the transmog window: not here, then here --- */
	g_assert_false(lf_ui_transmog_open(ui, FALSE));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_TRANSMOG));
	g_object_set(t->world.config, "transmog-anywhere", TRUE, NULL);
	g_assert_true(lf_transmog_service_available(t->transmog));
	g_assert_true(lf_ui_transmog_open(ui, FALSE));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_TRANSMOG));
	g_object_set(t->world.config, "transmog-anywhere", FALSE, NULL);
	g_assert_false(lf_transmog_service_available(t->transmog));
	/* two worn items with a look: the cuirass first (slot order) or the helm */
	g_assert_nonnull(lf_ui_transmog_get_line(ui, LF_UI_WINDOW_KIND_TRANSMOG, "item", 0));
	g_assert_nonnull(lf_ui_transmog_get_line(ui, LF_UI_WINDOW_KIND_TRANSMOG, "item", 1));
	g_assert_null(lf_ui_transmog_get_line(ui, LF_UI_WINDOW_KIND_TRANSMOG, "item", 2));
	g_assert_true(strstr(lf_ui_transmog_get_line(ui, LF_UI_WINDOW_KIND_TRANSMOG, "item", 0), "TestItem102") != NULL ||
	              strstr(lf_ui_transmog_get_line(ui, LF_UI_WINDOW_KIND_TRANSMOG, "item", 1), "TestItem102") != NULL);
	{
		guint cuirass_row;

		cuirass_row = strstr(lf_ui_transmog_get_line(ui, LF_UI_WINDOW_KIND_TRANSMOG, "item", 0), "TestItem102") != NULL ? 0 : 1;
		g_assert_true(lf_ui_transmog_select_item(ui, cuirass_row));
		/* the daedric cuirass is the one look it can take (the hidden looks fit a helm, not it) */
		g_assert_nonnull(lf_ui_transmog_get_line(ui, LF_UI_WINDOW_KIND_TRANSMOG, "look", 0));
		g_assert_null(lf_ui_transmog_get_line(ui, LF_UI_WINDOW_KIND_TRANSMOG, "look", 1));
		g_assert_nonnull(strstr(lf_ui_transmog_get_line(ui, LF_UI_WINDOW_KIND_TRANSMOG, "look", 0), "aedric"));
		g_assert_null(lf_ui_transmog_get_line(ui, LF_UI_WINDOW_KIND_TRANSMOG, "cost", 0));
		g_assert_true(lf_ui_transmog_select_look(ui, 0));
		g_assert_nonnull(strstr(lf_ui_transmog_get_line(ui, LF_UI_WINDOW_KIND_TRANSMOG, "cost", 0), "gold"));
		click(ui, "TransmogWindowApply");
		g_assert_cmpstr(lf_item_get_look(steel), ==, daedric_id);
		g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), <, 1000);
		g_assert_nonnull(strstr(lf_ui_transmog_get_line(ui, LF_UI_WINDOW_KIND_TRANSMOG, "item", cuirass_row), " *"));
		g_assert_nonnull(lf_ui_transmog_get_line(ui, LF_UI_WINDOW_KIND_TRANSMOG, "message", 0));
		/* reset is free */
		click(ui, "TransmogWindowReset");
		g_assert_null(lf_item_get_look(steel));
	}
	/* outfits through the buttons */
	g_assert_cmpstr(text_of(ui, "TransmogWindowOutfitName"), ==, "(new outfit)");
	click(ui, "TransmogWindowOutfitSave");
	g_assert_cmpstr(text_of(ui, "TransmogWindowOutfitName"), ==, "Outfit 1");
	{
		g_auto(GStrv) names = NULL;

		names = lf_transmog_list_outfits(t->transmog);
		g_assert_cmpuint(g_strv_length(names), ==, 1);
		g_assert_cmpstr(names[0], ==, "Outfit 1");
	}
	click(ui, "TransmogWindowOutfitNext");
	g_assert_cmpstr(text_of(ui, "TransmogWindowOutfitName"), ==, "(new outfit)");
	click(ui, "TransmogWindowOutfitPrev");
	g_assert_cmpstr(text_of(ui, "TransmogWindowOutfitName"), ==, "Outfit 1");
	click(ui, "TransmogWindowOutfitDelete");
	{
		g_auto(GStrv) names = NULL;

		names = lf_transmog_list_outfits(t->transmog);
		g_assert_cmpuint(g_strv_length(names), ==, 0);
	}
	click(ui, "TransmogWindowClose");
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_TRANSMOG));

	/* the action asks the place too */
	g_assert_true(lf_ui_windows_handle_action(ui, "transmog"));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_TRANSMOG));

	/* off: no windows open at all */
	g_object_set(t->world.config, "transmog-enabled", FALSE, NULL);
	g_assert_false(lf_ui_transmog_open_collections(ui));
	g_assert_false(lf_ui_transmog_open(ui, TRUE));
}

static void
test_shopkeeper_button(
	Shop          *t,
	gconstpointer  data
){
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(LfNpc) keeper = NULL;
	g_autoptr(LfNpc) tailor = NULL;
	g_autoptr(LfNpc) store = NULL;
	g_autoptr(GError) error = NULL;
	gint armory;
	gint clothier;
	gint general;

	(void)data;
	ui = lf_ui_manager_new(t->world.config, t->world.hooks);
	g_assert_true(lf_ui_windows_install(ui, t->session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(ui, 320, 200);
	armory = lf_tm6_add_building(t->session, LF_BUILDING_TYPE_ARMORER, 7, 7, 0, 10, 0, "Invented Armory");
	clothier = lf_tm6_add_building(t->session, LF_BUILDING_TYPE_CLOTHING_STORE, 7, 7, 1, 10, 0, "Invented Tailor");
	general = lf_tm6_add_building(t->session, LF_BUILDING_TYPE_GENERAL_STORE, 7, 7, 2, 10, 0, "Invented Store");

	/* an armourer: Repair, Talk, Sell, and the appearance button */
	keeper = lf_npc_new(LF_NPC_KIND_STATIC, 601);
	lf_npc_set_service(keeper, LF_NPC_SERVICE_MERCHANT);
	lf_npc_set_building_key(keeper, armory);
	g_assert_true(lf_ui_merchant_services_open(ui, keeper, &error));
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "MerchantServicesWindowTransmog")));
	g_assert_cmpstr(text_of(ui, "MerchantServicesWindowTransmog"), ==, "Change appearance");
	click(ui, "MerchantServicesWindowTransmog");
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MERCHANT_SERVICES));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_TRANSMOG));
	click(ui, "TransmogWindowClose");

	/* a tailor too */
	tailor = lf_npc_new(LF_NPC_KIND_STATIC, 602);
	lf_npc_set_service(tailor, LF_NPC_SERVICE_MERCHANT);
	lf_npc_set_building_key(tailor, clothier);
	g_assert_true(lf_ui_merchant_services_open(ui, tailor, &error));
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "MerchantServicesWindowTransmog")));
	click(ui, "MerchantServicesWindowExit");

	/* a general store does not change looks */
	store = lf_npc_new(LF_NPC_KIND_STATIC, 603);
	lf_npc_set_service(store, LF_NPC_SERVICE_MERCHANT);
	lf_npc_set_building_key(store, general);
	g_assert_true(lf_ui_merchant_services_open(ui, store, &error));
	g_assert_false(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "MerchantServicesWindowTransmog")));
	click(ui, "MerchantServicesWindowExit");

	/* switched off: not even at the armourer */
	g_object_set(t->world.config, "transmog-enabled", FALSE, NULL);
	g_assert_true(lf_ui_merchant_services_open(ui, keeper, &error));
	g_assert_false(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "MerchantServicesWindowTransmog")));
}

/* ------------------------------------------------------------------ */
/* scripts                                                             */
/* ------------------------------------------------------------------ */

static void
test_script(
	Tm            *t,
	gconstpointer  data
){
	g_autoptr(LfItem) steel = NULL;
	g_autoptr(LfItem) daedric = NULL;
	g_autoptr(LfItem) helm = NULL;
	g_autofree gchar *steel_uid = NULL;
	g_autofree gchar *helm_uid = NULL;
	g_autofree gchar *daedric_id = NULL;
	g_autofree gchar *source = NULL;

	(void)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("no Lua backend");
		return;
	}
	steel = make_armor(t, ARMOR_CUIRASS, PLATE_STEEL);
	daedric = make_armor(t, ARMOR_CUIRASS, PLATE_DAEDRIC);
	helm = make_armor(t, ARMOR_HELM, PLATE_STEEL);
	daedric_id = id_of(daedric);
	own(t, steel);
	own(t, daedric);
	own(t, helm);
	g_assert_cmpint(lf_equip_table_equip(lf_entity_get_equipment(LF_ENTITY(t->player)), steel, NULL), !=,
	                LF_EQUIP_SLOT_NONE);
	g_assert_cmpint(lf_equip_table_equip(lf_entity_get_equipment(LF_ENTITY(t->player)), helm, NULL), !=,
	                LF_EQUIP_SLOT_NONE);
	steel_uid = g_strdup_printf("%" G_GUINT64_FORMAT, lf_item_get_uid(steel));
	helm_uid = g_strdup_printf("%" G_GUINT64_FORMAT, lf_item_get_uid(helm));
	lf_entity_set_gold(LF_ENTITY(t->player), 1000);
	{
		g_autoptr(LfModHost) host = NULL;
		g_autoptr(GError) error = NULL;
		g_autofree gchar *dir = NULL;
		g_autofree gchar *path = NULL;
		g_autofree gchar *owner = NULL;
		GValue value = G_VALUE_INIT;
		LrgScripting *scripting;

		source = g_strdup_printf(
			"assert(lf.transmog.enabled())\n"
			"assert(not lf.transmog.available())\n"
			"local steel, helm, id = '%s', '%s', '%s'\n"
			"assert(lf.transmog.count() == 3)\n"
			"assert(lf.transmog.collected(id))\n"
			"assert(lf.transmog.item_state(steel) == 'collected')\n"
			"assert(lf.transmog.describe(steel) == 'Appearance collected')\n"
			"assert(lf.transmog.appearance(steel) ~= id)\n"
			"assert(lf.transmog.look(steel) == nil)\n"
			"assert(lf.transmog.can_apply(steel, id))\n"
			"assert(not lf.transmog.can_apply(steel, 'banana'))\n"
			"assert(lf.transmog.cost(steel, id) >= 5)\n"
			"assert(lf.transmog.cost(steel) == 0)\n"
			"assert(string.find(lf.transmog.candidates(steel), id, 1, true))\n"
			"assert(lf.transmog.name(id) ~= nil)\n"
			"assert(lf.transmog.slot_count('chest-armor') == 2)\n"
			"assert(lf.transmog.slot_total('chest-armor') > 2)\n"
			"assert(lf.transmog.tier_count('none') == 3)\n"
			"assert(lf.transmog.list('chest-armor', 'collected') ~= '')\n"
			"assert(lf.transmog.total() > 100)\n"
			"assert(lf.transmog.apply(steel, id))\n"
			"assert(lf.transmog.look(steel) == id)\n"
			"assert(not pcall(lf.transmog.apply, steel, id))\n"
			"assert(not pcall(lf.transmog.apply, steel, 'hidden.head'))\n"
			"assert(lf.transmog.apply(helm, 'hidden.head'))\n"
			"assert(lf.transmog.outfit_save('Script'))\n"
			"assert(lf.transmog.outfits() == 'Script')\n"
			"assert(lf.transmog.apply(steel))\n"
			"assert(lf.transmog.look(steel) == nil)\n"
			"assert(lf.transmog.outfit_wear('Script') >= 1)\n"
			"assert(lf.transmog.look(steel) == id)\n"
			"assert(lf.transmog.outfit_remove('Script'))\n"
			"assert(not lf.transmog.outfit_remove('Script'))\n"
			"assert(lf.transmog.favorite(id, true))\n"
			"assert(not lf.transmog.favorite('g9.t9.m9.v9'))\n"
			"assert(not pcall(lf.transmog.look, '99999999'))\n"
			"assert(not pcall(lf.transmog.list, 'nowhere'))\n"
			"assert(not pcall(lf.transmog.open))\n"
			"ok = true\n", steel_uid, helm_uid, daedric_id);
		dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
		g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
		path = g_build_filename(dir, "transmog.lua", NULL);
		g_assert_true(g_file_set_contents(path, source, -1, &error));
		host = lf_mod_host_new(t->world.config, t->world.hooks, NULL);
		lf_mod_host_set_session(host, t->session);
		owner = lf_mod_host_load_script_file(host, path, &error);
		g_assert_no_error(error);
		g_assert_nonnull(owner);
		scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));
		g_assert_true(lrg_scripting_get_global(scripting, "ok", &value, &error));
		g_assert_true(g_value_get_boolean(&value));
		g_value_unset(&value);
	}
	g_assert_cmpstr(lf_item_get_look(steel), ==, daedric_id);
	g_assert_true(lf_transmog_is_hidden_item(t->world.config, helm));
}

/*
 * test_tooltip_section:
 * M21 integration (U21.2 -> U21.3): the item tooltips' built-in
 * "appearance" section says what lf_transmog_describe_item() says:
 * "Appearance not collected" for a helm on the ground, "Appearance
 * collected" once it is in the pack, nothing on the worn item shown
 * beside the hovered one, nothing with transmog.enabled off.
 */
static gboolean
tooltip_has(
	LfItemTooltips *service,
	LfSession      *session,
	LfItem         *item,
	gboolean        comparison,
	const gchar    *text
){
	g_autoptr(LfTooltipContext) context = NULL;
	g_autoptr(LrgTooltip) tooltip = NULL;
	g_autoptr(GError) error = NULL;
	guint i;

	context = lf_tooltip_context_new(session, item, LF_TOOLTIP_SOURCE_INVENTORY);
	lf_tooltip_context_set_comparison(context, comparison);
	tooltip = lf_item_tooltips_build(service, context, &error);
	g_assert_no_error(error);
	g_assert_nonnull(tooltip);
	for (i = 0; i < lrg_tooltip_get_n_lines(tooltip); i++) {
		const gchar *left;

		left = lrg_tooltip_line_get_left(lrg_tooltip_get_line(tooltip, i));
		if (g_strcmp0(left, text) == 0)
			return TRUE;
	}
	return FALSE;
}

static void
test_tooltip_section(
	Tm            *t,
	gconstpointer  data
){
	g_autoptr(LfItem) helm = NULL;
	LfItemTooltips *service;

	(void)data;
	service = lf_item_tooltips_attach(t->session);
	g_assert_nonnull(service);
	helm = make_armor(t, ARMOR_HELM, PLATE_STEEL);
	g_assert_true(tooltip_has(service, t->session, helm, FALSE, "Appearance not collected"));
	g_assert_false(tooltip_has(service, t->session, helm, FALSE, "Appearance collected"));
	lf_item_collection_add(pack_of(t), helm);
	g_assert_true(tooltip_has(service, t->session, helm, FALSE, "Appearance collected"));
	g_assert_false(tooltip_has(service, t->session, helm, TRUE, "Appearance collected"));
	g_object_set(lf_session_get_config(t->session), "transmog-enabled", FALSE, NULL);
	g_assert_false(tooltip_has(service, t->session, helm, FALSE, "Appearance collected"));
	g_assert_false(tooltip_has(service, t->session, helm, FALSE, "Appearance not collected"));
}

/*
 * test_loot_filter_seam:
 * M21 integration (U21.2 -> U21.4): the session's loot filter asks the
 * collection whether an item's appearance is new: a rule with
 * new-appearance yes matches a helm whose look is not collected and
 * stops matching once the helm is in the pack.
 */
static void
test_loot_filter_seam(
	Tm            *t,
	gconstpointer  data
){
	g_autoptr(LfItem) helm = NULL;
	g_autoptr(LfLootRule) rule = NULL;
	LfLootFilter *filter;

	(void)data;
	g_assert_nonnull(lf_session_get_loot(t->session));
	filter = lf_loot_system_get_filter(lf_session_get_loot(t->session));
	rule = lf_loot_rule_new("new looks", LF_LOOT_ACTION_TAKE);
	lf_loot_rule_set_new_appearance(rule, LF_LOOT_TRI_YES);
	helm = make_armor(t, ARMOR_HELM, PLATE_STEEL);
	g_assert_true(lf_loot_filter_rule_matches(filter, rule, helm));
	lf_item_collection_add(pack_of(t), helm);
	g_assert_false(lf_loot_filter_rule_matches(filter, rule, helm));
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

#define ADD_TM(path, func) \
	g_test_add(path, Tm, NULL, tm_setup, func, tm_teardown)
#define ADD_SHOP(path, func) \
	g_test_add(path, Shop, NULL, shop_setup, func, shop_teardown)

	ADD_TM("/transmog/ids", test_ids);
	ADD_TM("/transmog/kinds", test_kinds);
	ADD_TM("/transmog/collect/ways", test_unlock_ways);
	ADD_TM("/transmog/collect/option-off", test_option_off);
	ADD_TM("/transmog/collect/counters", test_counters);
	ADD_SHOP("/transmog/collect/buy-then-sell", test_buy_then_sell);
	ADD_TM("/transmog/rules", test_rules);
	ADD_TM("/transmog/cost-and-apply", test_cost_and_apply);
	ADD_TM("/transmog/visual", test_visual);
	ADD_TM("/transmog/outfits", test_outfits);
	ADD_TM("/transmog/saved/item-state", test_item_state);
	ADD_TM("/transmog/saved/state", test_state);
	ADD_TM("/transmog/saved/save-game", test_save_game);
	ADD_TM("/transmog/saved/account", test_account);
	ADD_TM("/transmog/windows", test_windows);
	ADD_SHOP("/transmog/windows/shopkeeper-button", test_shopkeeper_button);
	ADD_TM("/transmog/script", test_script);
	ADD_TM("/transmog/tooltip-section", test_tooltip_section);
	ADD_TM("/transmog/loot-filter-seam", test_loot_filter_seam);

#undef ADD_TM
#undef ADD_SHOP
	return g_test_run();
}
