/*
 * test-big-content.c - the offline big content on M13's gates fixture:
 *                      sigil and Firmament effects, points, rewards,
 *                      super dungeons, Elite Gates, saving, /content
 *                      and lf.bigcontent from Lua (M19, U19.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the session cases are test-gates.c's (the synthetic world
 * whose dungeon blocks carry enemy and treasure markers; included here
 * with its main renamed so its fixture and helpers are ours).  Covered:
 * everything off by default (no hook is connected, every call refused);
 * every effect kind through its formula hook (attack damage, to hit,
 * armour, gold, price both ways, move speed, spell cost, spell
 * magnitude), the hooks connected only while an effect is on, the realm's
 * totals replacing the local ledger and giving it back; Firmament points
 * from levels and the respec's price; rewards (gold with the group's
 * loot scale, a tiered piece, a sigil by chance, points, the clear
 * counted); a super dungeon run from the street through its wings (the
 * refusals, the wing's layout and tag, the keeper stronger than a plain
 * foe, a wing opening the next, the full clear with its reward and
 * lockout, a locked-out run paying nothing, leaving the wing, saving
 * mid-run and the state's refusals); Elite Gates (opened by hand, the
 * Daedra and the warden stronger than an ordinary gate's, closing by the
 * sigil with the reward, the collapse after its own lifetime, the
 * scheduler waiting for enough closed gates and opening on time); the
 * /content command; and lf.bigcontent from Lua.
 */

#include <librefall.h>
#include <glib/gstdio.h>

#include "online/lf-world-game-private.h"

/* test-gates.c: its fixture, its helpers, its main renamed and declared */
gint lf_test_gates_main(gint argc, gchar **argv);
#define main lf_test_gates_main
#include "test-gates.c"
#undef main

/* ------------------------------------------------------------------ */
/* Helpers                                                            */

static LfBigContent *
content(Fx *f)
{
	LfBigContent *bc;

	bc = lf_big_content_get_for_session(f->session);
	g_assert_nonnull(bc);
	return bc;
}

static LfContentLedger *
ledger(Fx *f)
{
	return lf_big_content_get_ledger(content(f));
}

/* turns the big content on, from anywhere, for a high-enough character */
static void
bc_enable(
	Fx   *f,
	gint  level
){
	g_object_set(f->world.config, "bigcontent-enabled", TRUE, "bigcontent-anywhere", TRUE, "loot-tiers", TRUE, NULL);
	lf_entity_set_level(player(f), level);
}

/* a formula event of @point with a value and a flag, through the bus */
static gint
emit_value(
	Fx          *f,
	LfHookPoint  point,
	gint         value,
	const gchar *flag,
	gboolean     flag_value
){
	g_autoptr(LfHookEvent) event = NULL;

	event = lf_hook_event_new(point);
	lf_hook_event_set_int(event, "value", value);
	if (flag != NULL)
		lf_hook_event_set_boolean(event, flag, flag_value);
	lf_hook_bus_emit(f->world.hooks, event);
	return (gint)lf_hook_event_get_int(event, "value", -1);
}

static gdouble
emit_speed(
	Fx      *f,
	gdouble  value
){
	g_autoptr(LfHookEvent) event = NULL;

	event = lf_hook_event_new(LF_HOOK_FORMULA_MOVE_SPEED);
	lf_hook_event_set_double(event, "value", value);
	lf_hook_bus_emit(f->world.hooks, event);
	return lf_hook_event_get_double(event, "value", -1.0);
}

static void
unattune_all(Fx *f)
{
	g_autoptr(GPtrArray) attuned = NULL;
	guint i;

	attuned = lf_content_ledger_list_attuned(ledger(f));
	for (i = 0; i < attuned->len; i++)
		g_assert_true(lf_content_ledger_unattune(ledger(f), (const gchar *)g_ptr_array_index(attuned, i)));
}

static void
add_and_attune(
	Fx          *f,
	const gchar *id
){
	g_autoptr(GError) error = NULL;

	g_assert_true(lf_content_ledger_add_sigil(ledger(f), id, 1, &error));
	g_assert_true(lf_content_ledger_attune(ledger(f), id, &error));
	g_assert_no_error(error);
}

/* a typed command: started as a macro task, finished by a few ticks of the session */
static void
run_command(
	Fx            *f,
	LfMacroRunner *runner,
	const gchar   *text
){
	g_autoptr(GError) error = NULL;
	guint i;

	g_assert_true(lf_macro_runner_run_text(runner, "test", text, NULL, &error) > 0);
	g_assert_no_error(error);
	for (i = 0; i < 4; i++)
		lf_session_step(f->session, 0.05);
}

/* the kinds of the big content events seen, in order, "kind:id" */
typedef struct {
	GString *kinds;
	guint    announced;
	guint    messages;
} Spy;

static gboolean
on_event_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	Spy *spy;

	spy = (Spy *)user_data;
	g_string_append_printf(spy->kinds, "%s:%s;", lf_hook_event_get_string(event, "kind"),
	                       lf_hook_event_get_string(event, "id"));
	return FALSE;
}

static void
on_announce(
	LfBigContent *bc,
	const gchar  *text,
	gpointer      user_data
){
	(void)bc;
	(void)text;
	((Spy *)user_data)->announced++;
}

static void
on_message(
	LfSession   *session,
	const gchar *text,
	gpointer     user_data
){
	(void)session;
	(void)text;
	((Spy *)user_data)->messages++;
}

static void
spy_start(
	Fx   *f,
	Spy  *spy,
	guint *hook,
	gulong *announce,
	gulong *message
){
	spy->kinds = g_string_new(NULL);
	spy->announced = 0;
	spy->messages = 0;
	*hook = lf_hook_bus_connect_full(f->world.hooks, LF_HOOK_BIG_CONTENT_EVENT, "test", on_event_hook, spy, NULL, 0);
	*announce = g_signal_connect(content(f), "announce", G_CALLBACK(on_announce), spy);
	*message = g_signal_connect(f->session, "message", G_CALLBACK(on_message), spy);
}

static void
spy_stop(
	Fx    *f,
	Spy   *spy,
	guint  hook,
	gulong announce,
	gulong message
){
	lf_hook_bus_disconnect(f->world.hooks, hook);
	g_signal_handler_disconnect(content(f), announce);
	g_signal_handler_disconnect(f->session, message);
	g_string_free(spy->kinds, TRUE);
}

/* ------------------------------------------------------------------ */
/* Off                                                                */

static void
test_off(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfBigContent *bc;
	LfMacroRunner *runner;
	Spy spy;
	guint hook;
	gulong announce;
	gulong message;

	(void)data;
	bc = content(f);
	g_assert_true(lf_big_content_attach(f->session) == bc);
	g_assert_true(lf_big_content_get_session(bc) == f->session);
	g_assert_false(lf_big_content_is_enabled(bc));
	g_assert_cmpuint(lf_big_content_get_party_size(bc), ==, 1);

	/* nothing is refused wrongly and nothing is connected */
	g_assert_null(lf_big_content_give_sigil(bc, "ember-oath", 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_big_content_enter_super(bc, "drowned-reliquary", 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_big_content_open_elite_gate(bc, "ember-gate", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_big_content_summon_serpent(bc, "tide-wyrm", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_big_content_unlock(bc, "blade-edge", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_big_content_respec(bc, &error));
	g_clear_error(&error);
	lf_big_content_add_points(bc, 5, "test");
	g_assert_cmpuint(lf_content_ledger_get_points_earned(ledger(f)), ==, 0);

	/* a ledger with effects does not touch a formula while the option is off */
	add_and_attune(f, "ember-crown");
	add_and_attune(f, "ember-brand");
	g_assert_cmpuint(lf_hook_bus_get_handler_count(f->world.hooks, LF_HOOK_FORMULA_ATTACK_DAMAGE), ==, 0);
	g_assert_cmpint(emit_value(f, LF_HOOK_FORMULA_ATTACK_DAMAGE, 100, "player", TRUE), ==, 100);

	/* the ticks do nothing */
	lf_big_content_update(bc, 1.0);
	g_assert_null(lf_big_content_get_serpent(bc));
	g_assert_null(lf_big_content_get_elite_grade(bc));
	g_assert_null(lf_big_content_get_super_run(bc, NULL, NULL));
	g_assert_cmpuint(lf_big_content_get_keeper(bc), ==, 0);
	g_assert_cmpuint(lf_big_content_get_elite_next_opening(bc, "ember-gate"), ==, 0);

	/* /content says it is off */
	spy_start(f, &spy, &hook, &announce, &message);
	runner = lf_macro_runner_get_for_session(f->session);
	g_assert_true(lf_macro_runner_has_command(runner, "content"));
	run_command(f, runner, "/content sigils");
	g_assert_no_error(error);
	g_assert_cmpuint(spy.messages, ==, 1);
	spy_stop(f, &spy, hook, announce, message);
}

/* ------------------------------------------------------------------ */
/* The effects                                                        */

static void
test_effects(
	Fx            *f,
	gconstpointer  data
){
	LfHookBus *bus;
	gint amounts[LF_CONTENT_EFFECT_COUNT];
	guint i;

	(void)data;
	bus = f->world.hooks;
	bc_enable(f, 5);

	/* attack damage: the Ember Oath, two pieces (+4 %), three (+3 more) */
	g_assert_cmpuint(lf_hook_bus_get_handler_count(bus, LF_HOOK_FORMULA_ATTACK_DAMAGE), ==, 0);
	add_and_attune(f, "ember-crown");
	g_assert_cmpint(emit_value(f, LF_HOOK_FORMULA_ATTACK_DAMAGE, 100, "player", TRUE), ==, 100);
	add_and_attune(f, "ember-brand");
	g_assert_cmpuint(lf_hook_bus_get_handler_count(bus, LF_HOOK_FORMULA_ATTACK_DAMAGE), ==, 1);
	g_assert_cmpint(emit_value(f, LF_HOOK_FORMULA_ATTACK_DAMAGE, 100, "player", TRUE), ==, 104);
	/* only the player's blows */
	g_assert_cmpint(emit_value(f, LF_HOOK_FORMULA_ATTACK_DAMAGE, 100, "player", FALSE), ==, 100);
	add_and_attune(f, "ember-seal");
	g_assert_cmpint(emit_value(f, LF_HOOK_FORMULA_ATTACK_DAMAGE, 100, "player", TRUE), ==, 107);
	g_assert_cmpint(emit_value(f, LF_HOOK_FORMULA_ATTACK_DAMAGE, 0, "player", TRUE), ==, 0);

	/* to hit: the third piece's six points, the player's own attacks only */
	g_assert_cmpuint(lf_hook_bus_get_handler_count(bus, LF_HOOK_FORMULA_TO_HIT), ==, 1);
	g_assert_cmpint(emit_value(f, LF_HOOK_FORMULA_TO_HIT, 50, "player", TRUE), ==, 56);
	g_assert_cmpint(emit_value(f, LF_HOOK_FORMULA_TO_HIT, 50, "player", FALSE), ==, 50);

	/* armour: the Vigil's two pieces take four points off the foe's chance (six slots only: the
	 * Ember Oath leaves first) */
	unattune_all(f);
	g_assert_cmpint(emit_value(f, LF_HOOK_FORMULA_ATTACK_DAMAGE, 100, "player", TRUE), ==, 100);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(bus, LF_HOOK_FORMULA_ATTACK_DAMAGE), ==, 0);
	add_and_attune(f, "vigil-mantle");
	add_and_attune(f, "vigil-band");
	g_assert_cmpint(emit_value(f, LF_HOOK_FORMULA_ARMOR, 60, "player", TRUE), ==, 56);
	g_assert_cmpint(emit_value(f, LF_HOOK_FORMULA_ARMOR, 60, "player", FALSE), ==, 60);
	/* three pieces: spells 5 % cheaper, six points of armour more */
	add_and_attune(f, "vigil-ward");
	g_assert_cmpint(emit_value(f, LF_HOOK_FORMULA_SPELL_COST, 100, "player", TRUE), ==, 95);
	g_assert_cmpint(emit_value(f, LF_HOOK_FORMULA_SPELL_COST, 100, "player", FALSE), ==, 100);
	g_assert_cmpint(emit_value(f, LF_HOOK_FORMULA_ARMOR, 60, "player", TRUE), ==, 60 - 4 - 6);

	/* gold: the Wayfarer's pair; price: the trio, better both ways */
	unattune_all(f);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(bus, LF_HOOK_FORMULA_ARMOR), ==, 0);
	add_and_attune(f, "lot-coin");
	add_and_attune(f, "lot-knot");
	g_assert_cmpint(emit_value(f, LF_HOOK_FORMULA_GOLD, 100, NULL, FALSE), ==, 108);
	add_and_attune(f, "lot-lamp");
	g_assert_cmpint(emit_value(f, LF_HOOK_FORMULA_GOLD, 100, NULL, FALSE), ==, 114);
	g_assert_cmpint(emit_value(f, LF_HOOK_FORMULA_PRICE, 100, "selling", TRUE), ==, 105);
	g_assert_cmpint(emit_value(f, LF_HOOK_FORMULA_PRICE, 100, "selling", FALSE), ==, 95);

	/* the Firmament: stars of the road speed the player, the lamp's the magic */
	lf_content_ledger_add_points(ledger(f), 10);
	g_assert_true(lf_big_content_unlock(content(f), "road-milestone", NULL));
	g_assert_true(lf_big_content_unlock(content(f), "road-inn", NULL));
	g_assert_cmpfloat_with_epsilon(emit_speed(f, 6.0), 6.0 * 1.05, 1e-9);
	g_assert_true(lf_big_content_unlock(content(f), "lamp-wick", NULL));
	g_assert_true(lf_big_content_unlock(content(f), "lamp-oil", NULL));
	g_assert_cmpint(emit_value(f, LF_HOOK_FORMULA_SPELL_MAGNITUDE, 100, "player", TRUE), ==, 103);
	g_assert_cmpint(emit_value(f, LF_HOOK_FORMULA_SPELL_MAGNITUDE, 100, "player", FALSE), ==, 100);

	/* the realm's totals replace the ledger's, then give it back */
	for (i = 0; i < (guint)LF_CONTENT_EFFECT_COUNT; i++)
		amounts[i] = 0;
	amounts[LF_CONTENT_EFFECT_ATTACK_DAMAGE] = 10;
	lf_big_content_set_remote_effects(content(f), amounts);
	g_assert_cmpint(emit_value(f, LF_HOOK_FORMULA_ATTACK_DAMAGE, 100, "player", TRUE), ==, 110);
	g_assert_cmpint(emit_value(f, LF_HOOK_FORMULA_GOLD, 100, NULL, FALSE), ==, 100);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(bus, LF_HOOK_FORMULA_GOLD), ==, 0);
	lf_big_content_set_remote_effects(content(f), NULL);
	g_assert_cmpint(emit_value(f, LF_HOOK_FORMULA_ATTACK_DAMAGE, 100, "player", TRUE), ==, 100);
	g_assert_cmpint(emit_value(f, LF_HOOK_FORMULA_GOLD, 100, NULL, FALSE), ==, 114);

	/* unattuned and refunded: the hooks leave the bus */
	unattune_all(f);
	lf_content_ledger_respec(ledger(f));
	g_assert_false(lf_content_ledger_has_effects(ledger(f)));
	g_assert_cmpuint(lf_hook_bus_get_handler_count(bus, LF_HOOK_FORMULA_TO_HIT), ==, 0);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(bus, LF_HOOK_FORMULA_ARMOR), ==, 0);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(bus, LF_HOOK_FORMULA_ATTACK_DAMAGE), ==, 0);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(bus, LF_HOOK_FORMULA_GOLD), ==, 0);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(bus, LF_HOOK_FORMULA_PRICE), ==, 0);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(bus, LF_HOOK_FORMULA_MOVE_SPEED), ==, 0);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(bus, LF_HOOK_FORMULA_SPELL_COST), ==, 0);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(bus, LF_HOOK_FORMULA_SPELL_MAGNITUDE), ==, 0);

	/* switched off with effects on: the hooks go with the option */
	add_and_attune(f, "ember-crown");
	add_and_attune(f, "ember-brand");
	g_assert_cmpuint(lf_hook_bus_get_handler_count(bus, LF_HOOK_FORMULA_ATTACK_DAMAGE), ==, 1);
	g_object_set(f->world.config, "bigcontent-enabled", FALSE, NULL);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(bus, LF_HOOK_FORMULA_ATTACK_DAMAGE), ==, 0);
	g_assert_cmpint(emit_value(f, LF_HOOK_FORMULA_ATTACK_DAMAGE, 100, "player", TRUE), ==, 100);
}

/* ------------------------------------------------------------------ */
/* Points, the respec and rewards                                     */

static void
emit_level_up(
	Fx   *f,
	gint  level
){
	g_autoptr(LfHookEvent) event = NULL;

	event = lf_hook_event_new(LF_HOOK_LEVEL_UP);
	lf_hook_event_set_int(event, "level", level);
	lf_hook_bus_emit(f->world.hooks, event);
}

static void
test_points_and_respec(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	Spy spy;
	guint hook;
	gulong announce;
	gulong message;

	(void)data;
	bc_enable(f, 5);
	spy_start(f, &spy, &hook, &announce, &message);

	/* a point every five levels by default */
	emit_level_up(f, 4);
	g_assert_cmpuint(lf_content_ledger_get_points_earned(ledger(f)), ==, 0);
	emit_level_up(f, 5);
	g_assert_cmpuint(lf_content_ledger_get_points_earned(ledger(f)), ==, 1);
	emit_level_up(f, 6);
	emit_level_up(f, 10);
	g_assert_cmpuint(lf_content_ledger_get_points_earned(ledger(f)), ==, 2);
	g_object_set(f->world.config, "bigcontent-points-per-levels", 3, NULL);
	emit_level_up(f, 9);
	g_assert_cmpuint(lf_content_ledger_get_points_earned(ledger(f)), ==, 3);
	g_object_set(f->world.config, "bigcontent-points-per-levels", 0, NULL);
	emit_level_up(f, 15);
	g_assert_cmpuint(lf_content_ledger_get_points_earned(ledger(f)), ==, 3);
	g_assert_nonnull(strstr(spy.kinds->str, "points:"));
	g_assert_cmpuint(spy.messages, >=, 3);

	/* unlocking says so and refuses what the ledger refuses */
	lf_big_content_add_points(content(f), 4, "the test");
	g_assert_true(lf_big_content_unlock(content(f), "blade-edge", &error));
	g_assert_false(lf_big_content_unlock(content(f), "blade-tang", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_big_content_unlock(content(f), "blade-fuller", &error));
	g_assert_true(lf_big_content_unlock(content(f), "blade-point", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_content_ledger_get_points_spent(ledger(f)), ==, 4);

	/* the respec costs gold per point spent: refused when short, paid when not */
	g_object_set(f->world.config, "bigcontent-respec-gold", 100, NULL);
	lf_entity_set_gold(player(f), 399);
	g_assert_false(lf_big_content_respec(content(f), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpuint(lf_content_ledger_get_points_spent(ledger(f)), ==, 4);
	g_assert_cmpint(lf_entity_get_gold(player(f)), ==, 399);
	lf_entity_set_gold(player(f), 450);
	g_assert_true(lf_big_content_respec(content(f), &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_gold(player(f)), ==, 50);
	g_assert_cmpuint(lf_content_ledger_get_points_spent(ledger(f)), ==, 0);
	/* a respec of nothing is free */
	g_assert_true(lf_big_content_respec(content(f), &error));
	g_assert_cmpint(lf_entity_get_gold(player(f)), ==, 50);
	spy_stop(f, &spy, hook, announce, message);
}

static void
test_rewards(
	Fx            *f,
	gconstpointer  data
){
	const LfSuperDungeonDef *def;
	const gchar *sigil;
	LfItemCollection *items;
	guint before;
	gint gold;
	guint paid;

	(void)data;
	bc_enable(f, 10);
	def = lf_content_catalogue_find_super_dungeon(lf_big_content_get_catalogue(content(f)), "drowned-reliquary");
	g_assert_nonnull(def);
	items = lf_entity_get_items(player(f));

	/* a party of one: 60 gold a level, a piece, the sigil (always), two points, a clear */
	before = lf_item_collection_get_count(items);
	gold = lf_entity_get_gold(player(f));
	sigil = NULL;
	paid = lf_big_content_give_reward(content(f), &def->reward, 10, 1, "super:drowned-reliquary", 5, &sigil);
	g_assert_cmpuint(paid, ==, 600);
	g_assert_cmpint(lf_entity_get_gold(player(f)), ==, gold + 600);
	g_assert_cmpuint(lf_item_collection_get_count(items), >, before);
	g_assert_nonnull(sigil);
	g_assert_nonnull(strstr(sigil, "vigil-"));
	g_assert_cmpuint(lf_content_ledger_get_sigil_count(ledger(f), sigil), ==, 1);
	g_assert_cmpuint(lf_content_ledger_get_points_earned(ledger(f)), ==, 2);
	g_assert_cmpuint(lf_content_ledger_get_clears(ledger(f), "super:drowned-reliquary"), ==, 1);

	/* a group of five: the loot scale (2.0) doubles the gold */
	gold = lf_entity_get_gold(player(f));
	paid = lf_big_content_give_reward(content(f), &def->reward, 10, 5, "super:drowned-reliquary", 6, NULL);
	g_assert_cmpuint(paid, ==, 1200);
	g_assert_cmpint(lf_entity_get_gold(player(f)), ==, gold + 1200);
	g_assert_cmpuint(lf_content_ledger_get_clears(ledger(f), "super:drowned-reliquary"), ==, 2);
	/* the sets fill before they repeat: two rolls, two kinds of sigil */
	{
		g_autoptr(GPtrArray) owned = NULL;

		owned = lf_content_ledger_list_sigils(ledger(f));
		g_assert_cmpuint(owned->len, ==, 2);
	}

	/* a sigil by chance: none at chance 0 */
	{
		LfContentReward none;

		none = def->reward;
		none.sigil_chance = 0;
		sigil = "unset";
		lf_big_content_give_reward(content(f), &none, 10, 1, NULL, 7, &sigil);
		g_assert_null(sigil);
		g_assert_cmpuint(lf_content_ledger_get_clears(ledger(f), "super:drowned-reliquary"), ==, 2);
	}
}

/* ------------------------------------------------------------------ */
/* Super dungeons                                                     */

/* kills the keeper of the current wing */
static void
kill_keeper(Fx *f)
{
	LfEntity *keeper;
	guint64 id;

	id = lf_big_content_get_keeper(content(f));
	g_assert_cmpuint(id, !=, 0);
	keeper = lf_entity_manager_find(lf_session_get_entities(f->session), id);
	g_assert_nonnull(keeper);
	lf_entity_die(keeper, player(f));
}

static void
test_super_dungeon(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) saved = NULL;
	g_autofree gchar *key = NULL;
	const LfSuperDungeonDef *def;
	LfEntity *keeper;
	LfBigContent *bc;
	Spy spy;
	guint hook;
	gulong announce;
	gulong message;
	guint cleared;
	gint wing;
	gint gold;
	guint64 now;

	(void)data;
	bc = content(f);
	bc_enable(f, 8);
	def = lf_content_catalogue_find_super_dungeon(lf_big_content_get_catalogue(bc), "drowned-reliquary");
	go_outside(f);
	spy_start(f, &spy, &hook, &announce, &message);

	/* --- the refusals --- */
	g_assert_false(lf_big_content_enter_super(bc, "no-such-dungeon", 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(lf_big_content_enter_super(bc, "drowned-reliquary", 7, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(lf_big_content_enter_super(bc, "drowned-reliquary", 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_null(lf_big_content_get_super_run(bc, NULL, NULL));
	lf_entity_set_level(player(f), 3);
	g_assert_false(lf_big_content_enter_super(bc, "drowned-reliquary", 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	lf_entity_set_level(player(f), 8);
	/* far from the entrance without bigcontent.anywhere */
	g_object_set(f->world.config, "bigcontent-anywhere", FALSE, NULL);
	g_assert_false(lf_big_content_enter_super(bc, "drowned-reliquary", 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_object_set(f->world.config, "bigcontent-anywhere", TRUE, "bigcontent-super-dungeons", FALSE, NULL);
	g_assert_false(lf_big_content_enter_super(bc, "drowned-reliquary", 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_object_set(f->world.config, "bigcontent-super-dungeons", TRUE, NULL);
	g_assert_cmpstr(spy.kinds->str, ==, "");

	/* --- wing one from the street --- */
	g_assert_true(lf_big_content_enter_super(bc, "drowned-reliquary", 0, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(world(f)), ==, LF_SPACE_DUNGEON);
	g_assert_cmpstr(lf_custom_dungeon_get_tag(lf_world_get_custom_dungeon(world(f))), ==, "sd-1-1");
	key = lf_world_get_space_key(world(f));
	/* the location at the dungeon's pixel, else where the player stood: the synthetic map has
	 * only its own town, so the pixel is that of the street */
	g_assert_true(g_str_has_prefix(key, "dungeon:"));
	g_assert_true(g_str_has_suffix(key, ":sd-1-1"));
	g_assert_true(lf_online_room_key_parse(key, NULL, NULL, NULL));
	g_assert_cmpstr(lf_big_content_get_super_run(bc, &cleared, &wing), ==, "drowned-reliquary");
	g_assert_cmpuint(cleared, ==, 0);
	g_assert_cmpint(wing, ==, 0);
	/* the keeper: named, a champion, of the wing's kind, far above a plain foe's health */
	keeper = lf_entity_manager_find(lf_session_get_entities(f->session), lf_big_content_get_keeper(bc));
	g_assert_nonnull(keeper);
	g_assert_cmpstr(lf_entity_get_name(keeper), ==, "Brother Hollow, Warden of the Nave");
	g_assert_cmpint(lf_enemy_get_mobile_id(LF_ENEMY(keeper)), ==, 23);
	g_assert_cmpint(lf_enemy_get_rank(LF_ENEMY(keeper)), ==, LF_FOE_RANK_CHAMPION);
	g_assert_true(lf_enemy_is_hostile(LF_ENEMY(keeper)));
	{
		LfEntityManager *entities;
		gint plain_max;
		guint plain;
		guint i;

		entities = lf_session_get_entities(f->session);
		plain = 0;
		plain_max = 0;
		for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
			LfEntity *entity;

			entity = lf_entity_manager_get_entity(entities, i);
			if (!LF_IS_ENEMY(entity) || entity == keeper)
				continue;
			plain++;
			plain_max = MAX(plain_max, lf_entity_get_max_health(entity));
		}
		g_test_message("%u foes in the wing, the strongest %d health, the keeper %d", plain, plain_max,
		               lf_entity_get_max_health(keeper));
		g_assert_cmpuint(plain, >, 0);
		g_assert_cmpint(lf_entity_get_max_health(keeper), >, plain_max);
	}
	g_assert_nonnull(strstr(spy.kinds->str, "wing-entered:drowned-reliquary;"));

	/* the same run from a wing: the one after needs this one cleared */
	g_assert_false(lf_big_content_enter_super(bc, "drowned-reliquary", 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	/* a save mid-run keeps the run */
	saved = lf_big_content_save_state(bc);

	/* --- the keeper falls: a wing cleared, a point, the next opens --- */
	kill_keeper(f);
	g_assert_cmpstr(lf_big_content_get_super_run(bc, &cleared, NULL), ==, "drowned-reliquary");
	g_assert_cmpuint(cleared, ==, 1);
	g_assert_cmpuint(lf_content_ledger_get_points_earned(ledger(f)), ==, 1);
	g_assert_nonnull(strstr(spy.kinds->str, "wing-cleared:drowned-reliquary;"));
	g_assert_nonnull(strstr(lf_big_content_get_last_announcement(bc), "falls"));
	g_assert_false(strstr(spy.kinds->str, "super-completed") != NULL);
	g_assert_true(lf_big_content_enter_super(bc, "drowned-reliquary", 1, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_custom_dungeon_get_tag(lf_world_get_custom_dungeon(world(f))), ==, "sd-1-2");
	g_assert_cmpuint(lf_big_content_get_keeper(bc), !=, 0);

	/* a wing's layout is the run's: leave and come back, the same dungeon */
	{
		g_autofree gchar *first = NULL;
		g_autofree gchar *again = NULL;
		g_autoptr(GVariant) described = NULL;

		described = lf_custom_dungeon_to_variant(lf_world_get_custom_dungeon(world(f)));
		first = g_variant_print(described, FALSE);
		g_clear_pointer(&described, g_variant_unref);
		g_assert_true(lf_world_exit_interior(world(f), &error));
		g_assert_no_error(error);
		lf_big_content_update(bc, 0.1);
		g_assert_cmpstr(lf_big_content_get_super_run(bc, NULL, &wing), ==, "drowned-reliquary");
		g_assert_cmpint(wing, ==, -1);
		g_assert_cmpuint(lf_big_content_get_keeper(bc), ==, 0);
		g_assert_true(lf_big_content_enter_super(bc, "drowned-reliquary", 1, &error));
		described = lf_custom_dungeon_to_variant(lf_world_get_custom_dungeon(world(f)));
		again = g_variant_print(described, FALSE);
		g_assert_cmpstr(first, ==, again);
		g_assert_cmpuint(lf_big_content_get_keeper(bc), !=, 0);
	}
	kill_keeper(f);
	g_assert_true(lf_big_content_enter_super(bc, "drowned-reliquary", 2, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_custom_dungeon_get_tag(lf_world_get_custom_dungeon(world(f))), ==, "sd-1-3");

	/* --- the full clear: gold, a sigil, points, the lockout --- */
	gold = lf_entity_get_gold(player(f));
	now = lf_world_time_to_seconds(lf_session_get_world_time(f->session));
	kill_keeper(f);
	g_assert_nonnull(strstr(spy.kinds->str, "super-completed:drowned-reliquary;"));
	g_assert_cmpint(lf_entity_get_gold(player(f)), >=, gold + 60 * 8);
	g_assert_cmpuint(lf_content_ledger_get_clears(ledger(f), "super:drowned-reliquary"), ==, 1);
	{
		g_autoptr(GPtrArray) owned = NULL;

		owned = lf_content_ledger_list_sigils(ledger(f));
		g_assert_cmpuint(owned->len, ==, 1);
		g_assert_nonnull(strstr((const gchar *)g_ptr_array_index(owned, 0), "vigil-"));
	}
	/* three wings (1 each) and the clear's two */
	g_assert_cmpuint(lf_content_ledger_get_points_earned(ledger(f)), ==, 3 + 2);
	g_assert_cmpuint(lf_content_ledger_get_lockout(ledger(f), "super:drowned-reliquary"), ==,
	                 now + 7 * 24 * 3600);
	g_assert_true(lf_content_ledger_is_locked(ledger(f), "super:drowned-reliquary", now + 1));

	/* a finished run is replaced by the next; under the lockout the clear gives nothing */
	g_assert_true(lf_world_exit_interior(world(f), &error));
	lf_big_content_update(bc, 0.1);
	g_assert_true(lf_big_content_enter_super(bc, "drowned-reliquary", 0, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_custom_dungeon_get_tag(lf_world_get_custom_dungeon(world(f))), ==, "sd-2-1");
	kill_keeper(f);
	g_assert_true(lf_big_content_enter_super(bc, "drowned-reliquary", 1, &error));
	kill_keeper(f);
	g_assert_true(lf_big_content_enter_super(bc, "drowned-reliquary", 2, &error));
	gold = lf_entity_get_gold(player(f));
	kill_keeper(f);
	g_assert_cmpint(lf_entity_get_gold(player(f)), ==, gold);
	g_assert_cmpuint(lf_content_ledger_get_clears(ledger(f), "super:drowned-reliquary"), ==, 1);
	g_assert_nonnull(strstr(lf_big_content_get_last_announcement(bc), "no reward"));

	/* an abandoned run frees the hand: another dungeon may begin from the street */
	g_assert_true(lf_world_exit_interior(world(f), &error));
	lf_big_content_update(bc, 0.1);
	g_assert_true(lf_big_content_abandon_super(bc));
	g_assert_false(lf_big_content_abandon_super(bc));
	g_assert_null(lf_big_content_get_super_run(bc, NULL, NULL));

	/* --- the saved mid-run state comes back whole --- */
	g_assert_true(lf_big_content_restore_state(bc, saved, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_big_content_get_super_run(bc, &cleared, &wing), ==, "drowned-reliquary");
	g_assert_cmpuint(cleared, ==, 0);
	g_assert_cmpint(wing, ==, 0);
	g_assert_cmpuint(lf_content_ledger_get_clears(ledger(f), "super:drowned-reliquary"), ==, 0);
	(void)def;
	spy_stop(f, &spy, hook, announce, message);
}

/* ------------------------------------------------------------------ */
/* Elite Gates                                                        */

/* enters the open gate's plane and takes its sigil: a closed gate */
static void
close_by_sigil(Fx *f)
{
	g_autoptr(GError) error = NULL;

	g_assert_true(lf_gates_enter(f->gates, &error));
	g_assert_no_error(error);
	g_assert_true(lf_gates_take_sigil(f->gates, &error));
	g_assert_no_error(error);
}

/* the mean maximum health of the plane's plain foes (a kind's health is rolled for each foe,
 * so a kind's one number says little; a plane's mean says whether it was scaled) */
static gdouble
plane_mean_health(
	Fx    *f,
	guint *out_count
){
	LfEntityManager *entities;
	gdouble sum;
	guint count;
	guint i;

	entities = lf_session_get_entities(f->session);
	sum = 0.0;
	count = 0;
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;

		entity = lf_entity_manager_get_entity(entities, i);
		if (!LF_IS_ENEMY(entity) || lf_enemy_get_rank(LF_ENEMY(entity)) != LF_FOE_RANK_PLAIN)
			continue;
		sum += (gdouble)lf_entity_get_max_health(entity);
		count++;
	}
	*out_count = count;
	return count > 0 ? sum / (gdouble)count : 0.0;
}

static void
test_elite_gate(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfGate) gate = NULL;
	LfBigContent *bc;
	LfEntity *warden;
	Spy spy;
	guint hook;
	gulong announce;
	gulong message;
	gdouble normal_mean;
	gdouble elite_mean;
	gint normal_warden;
	gint gold;
	guint normal_count;
	guint elite_count;

	(void)data;
	bc = content(f);
	g_object_set(f->world.config, "loot-tiers", TRUE, NULL);
	go_outside(f);

	/* --- an ordinary gate first: the Daedra's health at this level --- */
	lf_entity_set_level(player(f), 10);
	gate = lf_gates_open_near_player(f->gates, &error);
	g_assert_no_error(error);
	g_assert_nonnull(gate);
	g_assert_true(lf_gates_enter(f->gates, &error));
	normal_mean = plane_mean_health(f, &normal_count);
	g_assert_cmpuint(normal_count, >=, 8);
	warden = lf_entity_manager_find(lf_session_get_entities(f->session), lf_gates_get_warden(f->gates));
	g_assert_nonnull(warden);
	normal_warden = lf_entity_get_max_health(warden);
	g_assert_true(lf_gates_leave_plane(f->gates, &error));
	g_assert_true(lf_gates_close(f->gates, LF_GATE_CLOSE_SCRIPT));
	g_clear_pointer(&gate, lf_gate_unref);

	/* --- off, then the refusals --- */
	g_assert_false(lf_big_content_open_elite_gate(bc, "ember-gate", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	bc_enable(f, 10);
	spy_start(f, &spy, &hook, &announce, &message);
	g_assert_false(lf_big_content_open_elite_gate(bc, "no-such-gate", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	lf_entity_set_level(player(f), 5);
	g_assert_false(lf_big_content_open_elite_gate(bc, "ember-gate", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	lf_entity_set_level(player(f), 10);
	g_object_set(f->world.config, "bigcontent-elite-gates", FALSE, NULL);
	g_assert_false(lf_big_content_open_elite_gate(bc, "ember-gate", &error));
	g_clear_error(&error);
	g_object_set(f->world.config, "bigcontent-elite-gates", TRUE, NULL);

	/* --- an Elite Gate by hand --- */
	g_assert_null(lf_big_content_get_elite_grade(bc));
	g_assert_true(lf_big_content_open_elite_gate(bc, "ember-gate", &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_big_content_get_elite_grade(bc), ==, "ember-gate");
	g_assert_nonnull(strstr(lf_big_content_get_last_announcement(bc), "Ember Gate"));
	g_assert_nonnull(strstr(spy.kinds->str, "elite-opened:ember-gate;"));
	/* one gate at a time */
	g_assert_false(lf_big_content_open_elite_gate(bc, "void-gate", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- its plane: the Daedra and the warden by the grade's multipliers --- */
	g_assert_true(lf_gates_enter(f->gates, &error));
	g_assert_no_error(error);
	lf_big_content_update(bc, 0.1);
	elite_mean = plane_mean_health(f, &elite_count);
	g_assert_cmpuint(elite_count, >=, 8);
	g_test_message("plain Daedra: %u foes of %.0f health, %u elite foes of %.0f", normal_count, normal_mean,
	               elite_count, elite_mean);
	/* the grade's 2.2 times the ordinary gate's, up to the rolls of each foe's health */
	g_assert_cmpfloat(elite_mean / normal_mean, >, 1.7);
	g_assert_cmpfloat(elite_mean / normal_mean, <, 2.8);
	warden = lf_entity_manager_find(lf_session_get_entities(f->session), lf_gates_get_warden(f->gates));
	g_assert_nonnull(warden);
	/* the warden's health is rolled too: about 2.2 times the ordinary gate's, allowing the roll */
	g_assert_cmpint(lf_entity_get_max_health(warden), >, (gint)((gdouble)normal_warden * 1.5));
	g_assert_cmpint(lf_entity_get_health(warden), ==, lf_entity_get_max_health(warden));
	/* once: another tick does not scale it again */
	{
		gint scaled;

		scaled = lf_entity_get_max_health(warden);
		lf_big_content_update(bc, 0.1);
		g_assert_cmpint(lf_entity_get_max_health(warden), ==, scaled);
	}

	/* --- the sigil closes it: the grade's reward --- */
	gold = lf_entity_get_gold(player(f));
	g_assert_true(lf_gates_take_sigil(f->gates, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_gold(player(f)), >=, gold + 110 * 10);
	g_assert_cmpuint(lf_content_ledger_get_sigil_count(ledger(f), "ember-brand") +
	                 lf_content_ledger_get_sigil_count(ledger(f), "ember-crown") +
	                 lf_content_ledger_get_sigil_count(ledger(f), "ember-seal") +
	                 lf_content_ledger_get_sigil_count(ledger(f), "ember-coal"), ==, 1);
	g_assert_cmpuint(lf_content_ledger_get_clears(ledger(f), "elite:ember-gate"), ==, 1);
	g_assert_cmpuint(lf_content_ledger_get_points_earned(ledger(f)), ==, 2);
	g_assert_null(lf_big_content_get_elite_grade(bc));
	g_assert_nonnull(strstr(spy.kinds->str, "elite-closed:ember-gate;"));

	/* --- the collapse comes after the grade's own lifetime, 36 game hours --- */
	g_assert_true(lf_big_content_open_elite_gate(bc, "ember-gate", &error));
	lf_world_time_raise_time(lf_session_get_world_time(f->session), 35.0 * 3600.0);
	lf_big_content_update(bc, 0.1);
	g_assert_cmpstr(lf_big_content_get_elite_grade(bc), ==, "ember-gate");
	lf_world_time_raise_time(lf_session_get_world_time(f->session), 2.0 * 3600.0);
	lf_big_content_update(bc, 0.1);
	g_assert_null(lf_big_content_get_elite_grade(bc));
	g_assert_false(gate_is_open(f->gates));
	g_assert_cmpuint(lf_content_ledger_get_clears(ledger(f), "elite:ember-gate"), ==, 1);
	g_assert_nonnull(strstr(lf_big_content_get_last_announcement(bc), "collapses"));
	spy_stop(f, &spy, hook, announce, message);
}

static void
test_elite_scheduler(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfBigContent *bc;
	guint64 next;
	guint i;

	(void)data;
	bc = content(f);
	bc_enable(f, 12);
	g_object_set(f->world.config, "gates-enabled", TRUE, "gates-chance", 0, "gates-raid-hours", 0, NULL);
	go_outside(f);
	next = lf_big_content_get_elite_next_opening(bc, "ember-gate");
	g_assert_cmpuint(next, >, 0);
	g_assert_cmpuint(lf_big_content_get_elite_next_opening(bc, "no-such-gate"), ==, 0);

	/* with no ordinary gate closed (it needs two) windows come and go, nothing opens */
	for (i = 0; i < 400; i++) {
		lf_world_time_raise_time(lf_session_get_world_time(f->session), 3600.0);
		lf_big_content_update(bc, 0.1);
	}
	g_assert_null(lf_big_content_get_elite_grade(bc));
	g_assert_false(gate_is_open(f->gates));

	/* two closed gates: the next window that opens opens an Elite Gate */
	{
		g_autoptr(LfGate) gate = NULL;

		gate = lf_gates_open_near_player(f->gates, &error);
		g_assert_no_error(error);
		close_by_sigil(f);
		g_clear_pointer(&gate, lf_gate_unref);
		gate = lf_gates_open_near_player(f->gates, &error);
		g_assert_no_error(error);
		close_by_sigil(f);
	}
	g_assert_cmpuint(lf_gates_get_closed_count(f->gates), ==, 2);
	/* the ordinary scheduler's cooldown does not hold the elite one: it has its own windows */
	for (i = 0; i < 24 * 40 && lf_big_content_get_elite_grade(bc) == NULL; i++) {
		lf_world_time_raise_time(lf_session_get_world_time(f->session), 3600.0);
		lf_big_content_update(bc, 0.1);
	}
	g_assert_cmpstr(lf_big_content_get_elite_grade(bc), ==, "ember-gate");
	g_assert_true(gate_is_open(f->gates));
	{
		g_autoptr(LfGate) gate = NULL;

		gate = lf_gates_get_open(f->gates);
		g_assert_cmpuint(gate->id, ==, 3);
	}
}

/* ------------------------------------------------------------------ */
/* The realm's wings from a session                                   */

static void
test_session_source_wing(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfServerSessionSource) source = NULL;
	g_autoptr(LfCustomDungeon) dungeon = NULL;
	g_autoptr(GVariant) plan = NULL;
	g_autoptr(GVariant) plain = NULL;
	g_autoptr(GVariant) foes = NULL;
	g_autoptr(GVariant) rolled = NULL;
	g_autoptr(GError) error = NULL;
	const LfSuperDungeonDef *def;
	const LfSuperWing *wing;
	GVariantIter iter;
	GVariant *foe;
	guint count;
	gint keep_x;
	gint keep_z;

	(void)data;
	def = lf_content_catalogue_find_super_dungeon(lf_content_catalogue_get_builtin(), "drowned-reliquary");
	wing = (const LfSuperWing *)g_ptr_array_index(def->wings, 0);
	source = lf_server_session_source_new(f->session);
	g_assert_nonnull(lf_server_session_source_get_maps(source));

	/* a tagged dungeon room nobody registered is empty, not the pixel's ordinary dungeon */
	plan = lf_server_room_source_build_plan(LF_SERVER_ROOM_SOURCE(source), "dungeon:100,200:sd-9-1", &error);
	g_assert_no_error(error);
	g_assert_nonnull(plan);
	g_assert_cmpuint(g_variant_n_children(plan), ==, 0);
	g_clear_pointer(&plan, g_variant_unref);

	/* a wing's layout the realm and a client both make: the same bytes */
	dungeon = lf_super_wing_make(world(f), wing, "sd-9-1", 12345, &keep_x, &keep_z, &error);
	g_assert_no_error(error);
	g_assert_nonnull(dungeon);
	{
		g_autoptr(LfCustomDungeon) twin = NULL;
		g_autofree gchar *a = NULL;
		g_autofree gchar *b = NULL;
		g_autoptr(GVariant) va = NULL;
		g_autoptr(GVariant) vb = NULL;

		twin = lf_super_wing_make(world(f), wing, "sd-9-1", 12345, NULL, NULL, &error);
		g_assert_no_error(error);
		va = lf_custom_dungeon_to_variant(dungeon);
		vb = lf_custom_dungeon_to_variant(twin);
		a = g_variant_print(va, FALSE);
		b = g_variant_print(vb, FALSE);
		g_assert_cmpstr(a, ==, b);
	}
	{
		g_autofree gchar *room_key = NULL;

		room_key = lf_super_wing_room_key(100, 200, "sd-9-1");
		g_assert_cmpstr(room_key, ==, "dungeon:100,200:sd-9-1");
	}
	g_assert_true(lf_server_session_source_add_custom_dungeon(source, "dungeon:100,200:sd-9-1", dungeon, NULL));
	/* only tagged dungeon rooms are custom dungeons */
	g_assert_false(lf_server_session_source_add_custom_dungeon(source, "dungeon:100,200", dungeon, NULL));
	g_assert_false(lf_server_session_source_add_custom_dungeon(source, "exterior:100,200", dungeon, NULL));
	g_assert_false(lf_server_session_source_add_custom_dungeon(source, "not a key", dungeon, NULL));

	/* the plan: the enemies the custom dungeon's markers hold, of the wing's roster */
	plan = lf_server_room_source_build_plan(LF_SERVER_ROOM_SOURCE(source), "dungeon:100,200:sd-9-1", &error);
	g_assert_no_error(error);
	g_assert_nonnull(plan);
	foes = g_variant_lookup_value(plan, "foes", G_VARIANT_TYPE("aa{sv}"));
	g_assert_nonnull(foes);
	count = 0;
	g_variant_iter_init(&iter, foes);
	while ((foe = g_variant_iter_next_value(&iter)) != NULL) {
		gint32 mobile;
		guint i;
		gboolean in_roster;

		g_assert_true(g_variant_lookup(foe, "mobile", "i", &mobile));
		in_roster = FALSE;
		for (i = 0; i < wing->roster->len; i++)
			if (g_array_index(wing->roster, gint, i) == mobile)
				in_roster = TRUE;
		g_assert_true(in_roster);
		count++;
		g_variant_unref(foe);
	}
	g_test_message("%u foes in the wing's plan", count);
	g_assert_cmpuint(count, >, 0);

	/* forgotten: empty again; the pixel's own dungeon is untouched by it */
	g_assert_true(lf_server_session_source_remove_custom_dungeon(source, "dungeon:100,200:sd-9-1"));
	g_assert_false(lf_server_session_source_remove_custom_dungeon(source, "dungeon:100,200:sd-9-1"));
	g_clear_pointer(&plan, g_variant_unref);
	plan = lf_server_room_source_build_plan(LF_SERVER_ROOM_SOURCE(source), "dungeon:100,200:sd-9-1", &error);
	g_assert_no_error(error);
	g_assert_cmpuint(g_variant_n_children(plan), ==, 0);

	/* the reward's gear, rolled by the session's gear rules */
	g_object_set(f->world.config, "loot-tiers", TRUE, NULL);
	rolled = g_variant_ref_sink(lf_server_session_source_roll_item(source, (gint)LF_ITEM_TIER_RARE, 10, 77));
	g_assert_nonnull(rolled);
	g_assert_cmpuint(g_variant_n_children(rolled), ==, 1);
	{
		const gchar *name;
		guint8 tier;
		guint32 value;
		g_autoptr(GVariant) state = NULL;

		g_variant_get_child(rolled, 0, "(&syu@ay)", &name, &tier, &value, &state);
		g_assert_cmpuint(strlen(name), >, 0);
		g_assert_cmpuint(g_variant_get_size(state), >, 0);
	}
	/* the same seed rolls the same piece (the item's own uid differs, so not byte for byte) */
	{
		g_autoptr(GVariant) again = NULL;
		const gchar *name_a;
		const gchar *name_b;
		guint8 tier_a;
		guint8 tier_b;
		guint32 value_a;
		guint32 value_b;

		again = g_variant_ref_sink(lf_server_session_source_roll_item(source, (gint)LF_ITEM_TIER_RARE, 10, 77));
		g_variant_get_child(rolled, 0, "(&syu@ay)", &name_a, &tier_a, &value_a, NULL);
		g_variant_get_child(again, 0, "(&syu@ay)", &name_b, &tier_b, &value_b, NULL);
		g_assert_cmpstr(name_a, ==, name_b);
		g_assert_cmpuint(tier_a, ==, tier_b);
		g_assert_cmpuint(value_a, ==, value_b);
	}
}

/* ------------------------------------------------------------------ */
/* Saving                                                             */

static void
test_save_state(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GVariant) saved = NULL;
	g_autoptr(GVariant) again = NULL;
	g_autoptr(GError) error = NULL;
	LfBigContent *bc;
	guint cleared;
	gint wing;

	(void)data;
	bc = content(f);
	bc_enable(f, 8);
	go_outside(f);
	add_and_attune(f, "ember-crown");
	lf_content_ledger_add_points(ledger(f), 3);
	g_assert_true(lf_big_content_open_elite_gate(bc, "ember-gate", &error));
	g_assert_no_error(error);
	g_assert_true(lf_big_content_enter_super(bc, "drowned-reliquary", 0, &error));
	g_assert_no_error(error);
	kill_keeper(f);

	saved = lf_big_content_save_state(bc);
	g_assert_true(g_variant_is_of_type(saved, G_VARIANT_TYPE_VARDICT));
	lf_big_content_reset(bc);
	g_assert_null(lf_big_content_get_super_run(bc, NULL, NULL));
	g_assert_null(lf_big_content_get_elite_grade(bc));
	g_assert_cmpuint(lf_content_ledger_get_points_earned(ledger(f)), ==, 0);
	g_assert_true(lf_big_content_restore_state(bc, saved, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_big_content_get_super_run(bc, &cleared, &wing), ==, "drowned-reliquary");
	g_assert_cmpuint(cleared, ==, 1);
	g_assert_cmpuint(lf_content_ledger_get_points_earned(ledger(f)), ==, 3 + 1);
	g_assert_cmpstr(lf_big_content_get_elite_grade(bc), ==, "ember-gate");
	g_assert_true(lf_content_ledger_is_attuned(ledger(f), "ember-crown"));
	again = lf_big_content_save_state(bc);
	g_assert_true(g_variant_equal(saved, again));

	/* a reset forgets; a new game's hook does the same */
	lf_big_content_reset(bc);
	g_assert_cmpuint(lf_content_ledger_get_points_earned(ledger(f)), ==, 0);
	g_assert_false(lf_content_ledger_is_attuned(ledger(f), "ember-crown"));
}

/* a state with one key replaced */
static GVariant *
with_key(
	GVariant    *state,
	const gchar *key,
	GVariant    *value
){
	GVariantDict dict;

	g_variant_dict_init(&dict, state);
	if (value != NULL)
		g_variant_dict_insert_value(&dict, key, value);
	else
		g_variant_dict_remove(&dict, key);
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

static void
test_save_refusals(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GVariant) good = NULL;
	g_autoptr(GVariant) before = NULL;
	g_autoptr(GVariant) after = NULL;
	LfBigContent *bc;
	GVariant *bad[10];
	guint i;

	(void)data;
	bc = content(f);
	bc_enable(f, 8);
	go_outside(f);
	add_and_attune(f, "ember-brand");
	lf_big_content_enter_super(bc, "drowned-reliquary", 0, NULL);
	good = lf_big_content_save_state(bc);
	before = lf_big_content_save_state(bc);

	bad[0] = g_variant_ref_sink(g_variant_new_string("no"));
	bad[1] = with_key(good, "ledger", NULL);
	bad[2] = with_key(good, "super", NULL);
	bad[3] = with_key(good, "next-run", g_variant_new_uint32(0));
	bad[4] = with_key(good, "ledger", g_variant_new_parsed("@a{sv} {'earned': <uint32 5>}"));
	bad[5] = with_key(good, "super", g_variant_new_parsed("{'active': <true>, 'id': <'no-such'>, 'serial': <uint32 1>, "
	                  "'seed': <uint64 1>, 'cleared': <uint32 0>, 'wing': <int32 0>, 'keeper': <uint64 0>, "
	                  "'keeper-slain': <false>, 'locked': <false>, 'rewarded': <false>, 'slain': <uint32 0>}"));
	bad[6] = with_key(good, "super", g_variant_new_parsed("{'active': <true>, 'id': <'drowned-reliquary'>, "
	                  "'serial': <uint32 1>, 'seed': <uint64 1>, 'cleared': <uint32 99>, 'wing': <int32 0>, "
	                  "'keeper': <uint64 0>, 'keeper-slain': <false>, 'locked': <false>, 'rewarded': <false>, "
	                  "'slain': <uint32 0>}"));
	bad[7] = with_key(good, "elite", g_variant_new_parsed("{'windows': <@a{st} {}>, 'open': <true>, "
	                  "'grade': <'no-such'>, 'gate': <uint32 3>, 'level': <int32 5>, 'warden-scaled': <false>}"));
	bad[8] = with_key(good, "serpent", g_variant_new_parsed("{'windows': <@a{st} {}>, 'up': <true>}"));
	bad[9] = with_key(good, "elite", g_variant_new_parsed("{'windows': <@a{st} {'': uint64 4}>, 'open': <false>}"));
	for (i = 0; i < G_N_ELEMENTS(bad); i++) {
		g_autoptr(GError) error = NULL;

		g_assert_false(lf_big_content_restore_state(bc, bad[i], &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		/* nothing changed */
		g_clear_pointer(&after, g_variant_unref);
		after = lf_big_content_save_state(bc);
		g_assert_true(g_variant_equal(before, after));
		g_variant_unref(bad[i]);
	}
}

/* ------------------------------------------------------------------ */
/* /content and Lua                                                   */

/* the command the realm was handed last */
static gchar *remote_sent = NULL;

static gboolean
take_command(
	LfBigContent *self,
	const gchar  *command,
	gpointer      user_data
){
	(void)self;
	(void)user_data;
	g_free(remote_sent);
	remote_sent = g_strdup(command);
	return TRUE;
}

static void
test_command(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfMacroRunner *runner;
	Spy spy;
	guint hook;
	gulong announce;
	gulong message;

	(void)data;
	bc_enable(f, 12);
	go_outside(f);
	runner = lf_macro_runner_get_for_session(f->session);
	spy_start(f, &spy, &hook, &announce, &message);

	run_command(f, runner, "/content");
	g_assert_cmpuint(spy.messages, >=, 1);
	spy.messages = 0;
	run_command(f, runner, "/content dungeons");
	g_assert_cmpuint(spy.messages, ==, 3);
	spy.messages = 0;
	run_command(f, runner, "/content firmament");
	g_assert_cmpuint(spy.messages, >=, 19);
	spy.messages = 0;

	/* attune what is owned, say so when it is not */
	g_assert_true(lf_content_ledger_add_sigil(ledger(f), "ember-seal", 1, &error));
	run_command(f, runner, "/content attune ember-seal");
	g_assert_true(lf_content_ledger_is_attuned(ledger(f), "ember-seal"));
	run_command(f, runner, "/content attune ember-coal");
	g_assert_false(lf_content_ledger_is_attuned(ledger(f), "ember-coal"));
	run_command(f, runner, "/content unattune ember-seal");
	g_assert_false(lf_content_ledger_is_attuned(ledger(f), "ember-seal"));

	/* points and stars */
	lf_content_ledger_add_points(ledger(f), 2);
	run_command(f, runner, "/content unlock blade-edge");
	g_assert_true(lf_content_ledger_is_node_unlocked(ledger(f), "blade-edge"));
	run_command(f, runner, "/content refund blade-edge");
	g_assert_false(lf_content_ledger_is_node_unlocked(ledger(f), "blade-edge"));

	/* a run from the street, an Elite Gate, a serpent (no ship) */
	run_command(f, runner, "/content enter drowned-reliquary");
	g_assert_cmpstr(lf_big_content_get_super_run(content(f), NULL, NULL), ==, "drowned-reliquary");
	run_command(f, runner, "/content abandon");
	g_assert_null(lf_big_content_get_super_run(content(f), NULL, NULL));
	run_command(f, runner, "/content serpent tide-wyrm");
	g_assert_null(lf_big_content_get_serpent(content(f)));
	run_command(f, runner, "/content nonsense");
	spy_stop(f, &spy, hook, announce, message);

	/* the realm takes every command while the player plays on one */
	g_assert_false(lf_big_content_run_remote(content(f), "status"));
	lf_big_content_set_remote(content(f), take_command, NULL, NULL);
	run_command(f, runner, "/content start super drowned-reliquary");
	g_assert_cmpstr(remote_sent, ==, "start super drowned-reliquary");
	g_assert_true(lf_big_content_harpoon_action(content(f)));
	g_assert_cmpstr(remote_sent, ==, "harpoon");
	run_command(f, runner, "/content");
	g_assert_cmpstr(remote_sent, ==, "status");
	lf_big_content_set_remote(content(f), NULL, NULL, NULL);
	g_assert_false(lf_big_content_run_remote(content(f), "status"));
	g_clear_pointer(&remote_sent, g_free);
}

static void
test_bigcontent_script(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *owner = NULL;
	GValue value = G_VALUE_INIT;
	LrgScripting *scripting;
	static const gchar source[] =
		"assert(not lf.bigcontent.enabled())\n"
		"assert(not pcall(lf.bigcontent.give_sigil, 'ember-oath'))\n"
		"assert(lf.bigcontent.points() == 0)\n"
		"lf.config_set('bigcontent.enabled', true)\n"
		"lf.config_set('bigcontent.anywhere', true)\n"
		"lf.config_set('loot.tiers', true)\n"
		"assert(lf.bigcontent.enabled())\n"
		"assert(lf.bigcontent.party_size() == 1)\n"
		"local piece = lf.bigcontent.give_sigil('ember-oath', 3)\n"
		"assert(string.find(piece, 'ember-', 1, true))\n"
		"assert(lf.bigcontent.sigil_count(piece) == 1)\n"
		"assert(lf.bigcontent.sigils() == piece .. ':1')\n"
		"assert(lf.bigcontent.attune(piece))\n"
		"assert(lf.bigcontent.attuned() == piece)\n"
		"assert(lf.bigcontent.set_pieces('ember-oath') == 1)\n"
		"assert(lf.bigcontent.effect('attack-damage') == 0)\n"
		"assert(not pcall(lf.bigcontent.effect, 'luck'))\n"
		"assert(lf.bigcontent.unattune(piece))\n"
		"assert(not lf.bigcontent.unattune(piece))\n"
		"assert(not pcall(lf.bigcontent.attune, 'nope'))\n"
		"lf.bigcontent.add_points(4, 'a test')\n"
		"assert(lf.bigcontent.points() == 4 and lf.bigcontent.points_earned() == 4)\n"
		"assert(lf.bigcontent.unlock('blade-edge'))\n"
		"assert(lf.bigcontent.effect('attack-damage') == 2)\n"
		"assert(not pcall(lf.bigcontent.unlock, 'blade-tang'))\n"
		"assert(lf.bigcontent.nodes() == 'blade-edge')\n"
		"assert(lf.bigcontent.refund('blade-edge'))\n"
		"assert(lf.bigcontent.nodes() == '')\n"
		"assert(lf.bigcontent.lockout('super:drowned-reliquary') == 0)\n"
		"assert(lf.bigcontent.clears('super:drowned-reliquary') == 0)\n"
		"assert(lf.bigcontent.super_run() == nil and lf.bigcontent.keeper() == nil)\n"
		"assert(lf.bigcontent.enter_super('drowned-reliquary', 0))\n"
		"assert(lf.bigcontent.super_run() == 'drowned-reliquary')\n"
		"assert(lf.bigcontent.super_cleared() == 0)\n"
		"assert(lf.bigcontent.keeper() ~= nil)\n"
		"assert(lf.bigcontent.abandon_super())\n"
		"assert(not lf.bigcontent.abandon_super())\n"
		"assert(lf.bigcontent.elite_grade() == nil)\n"
		"assert(lf.bigcontent.elite_next('ember-gate') > 0)\n"
		"assert(not pcall(lf.bigcontent.summon_serpent, 'tide-wyrm'))\n"
		"assert(lf.bigcontent.serpent() == nil and lf.bigcontent.serpent_health() == 0)\n"
		"assert(lf.bigcontent.serpent_phase() == nil)\n"
		"assert(not pcall(lf.bigcontent.harpoon))\n"
		"assert(lf.bigcontent.update(0.5))\n"
		"assert(lf.bigcontent.announcement() ~= nil)\n"
		"ok = true\n";

	(void)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("no Lua backend in the linked libregnum");
		return;
	}
	lf_entity_set_level(player(f), 8);
	go_outside(f);
	dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, "bigcontent.lua", NULL);
	g_assert_true(g_file_set_contents(path, source, -1, &error));
	host = lf_mod_host_new(f->world.config, f->world.hooks, NULL);
	lf_mod_host_set_session(host, f->session);
	owner = lf_mod_host_load_script_file(host, path, &error);
	g_assert_no_error(error);
	g_assert_nonnull(owner);
	scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));
	g_assert_true(lrg_scripting_get_global(scripting, "ok", &value, &error));
	g_assert_true(g_value_get_boolean(&value));
	g_value_unset(&value);
}

/* ------------------------------------------------------------------ */
/* Mods' overlays and the realm's news                                */

static void
test_mod_overlay(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *mod = NULL;
	g_autofree gchar *file = NULL;
	g_autofree gchar *lower = NULL;
	g_autofree gchar *lower_file = NULL;
	LfVfs *vfs;
	LfBigContent *bc;

	(void)data;
	bc = content(f);
	vfs = lf_session_get_vfs(f->session);
	g_assert_nonnull(vfs);
	/* no mod: the built-in catalogue */
	g_assert_true(lf_big_content_refresh_catalogue(bc, &error));
	g_assert_true(lf_big_content_get_catalogue(bc) == lf_content_catalogue_get_builtin());

	/* two mods, each a big-content.yaml in its data overlay: both, the lower first */
	lower = g_build_filename(f->world.root, "mod-lower", NULL);
	mod = g_build_filename(f->world.root, "mod-upper", NULL);
	g_assert_cmpint(g_mkdir_with_parents(lower, 0700), ==, 0);
	g_assert_cmpint(g_mkdir_with_parents(mod, 0700), ==, 0);
	lower_file = g_build_filename(lower, LF_BIG_CONTENT_OVERLAY_FILE, NULL);
	file = g_build_filename(mod, LF_BIG_CONTENT_OVERLAY_FILE, NULL);
	g_assert_true(g_file_set_contents(lower_file,
		"version: 1\n"
		"sigil-sets:\n"
		"  - id: moth-veil\n"
		"    name: The Moth Veil\n"
		"    pieces:\n"
		"      - { id: moth-wing, name: Wing, slot: crown }\n"
		"      - { id: moth-dust, name: Dust, slot: band }\n"
		"    bonuses:\n"
		"      - { pieces: 2, effects: [ { kind: gold, amount: 10 } ] }\n"
		"shared-quests: { claim-cap: 6 }\n", -1, &error));
	g_assert_true(g_file_set_contents(file,
		"version: 1\n"
		"super-dungeons:\n"
		"  - id: moth-cellar\n"
		"    name: The Moth Cellar\n"
		"    map: [ 120, 210 ]\n"
		"    reward: { sigil-set: moth-veil, sigil-chance: 1000 }\n"
		"    wings:\n"
		"      - { name: The Cellar, keeper: The Moth Queen, keeper-mobile: 3, roster: [ 0, 3 ] }\n"
		"shared-quests: { claim-cap: 8 }\n", -1, &error));
	lf_vfs_add_overlay(vfs, lower, "moth-lower");
	lf_vfs_add_overlay(vfs, mod, "moth-upper");
	g_assert_true(lf_big_content_refresh_catalogue(bc, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_content_catalogue_get_document_count(lf_big_content_get_catalogue(bc)), ==, 3);
	g_assert_nonnull(lf_content_catalogue_find_super_dungeon(lf_big_content_get_catalogue(bc), "moth-cellar"));
	g_assert_cmpuint(lf_content_catalogue_get_shared_rules(lf_big_content_get_catalogue(bc))->claim_cap, ==, 8);
	/* the ledger follows: a sigil of the mod's set gives the mod's bonus */
	g_assert_true(lf_content_ledger_get_catalogue(ledger(f)) == lf_big_content_get_catalogue(bc));
	bc_enable(f, 10);
	g_assert_true(lf_content_ledger_add_sigil(ledger(f), "moth-wing", 1, NULL));
	g_assert_true(lf_content_ledger_add_sigil(ledger(f), "moth-dust", 1, NULL));
	g_assert_true(lf_content_ledger_attune(ledger(f), "moth-wing", NULL));
	g_assert_true(lf_content_ledger_attune(ledger(f), "moth-dust", NULL));
	g_assert_cmpint(lf_content_ledger_get_effect(ledger(f), LF_CONTENT_EFFECT_GOLD), ==, 10);

	/* the mod goes: its sigils stay on record without effect */
	lf_vfs_remove_overlays(vfs, "moth-lower");
	lf_vfs_remove_overlays(vfs, "moth-upper");
	g_assert_true(lf_big_content_refresh_catalogue(bc, &error));
	g_assert_true(lf_big_content_get_catalogue(bc) == lf_content_catalogue_get_builtin());
	g_assert_cmpuint(lf_content_ledger_get_sigil_count(ledger(f), "moth-wing"), ==, 1);
	g_assert_cmpint(lf_content_ledger_get_effect(ledger(f), LF_CONTENT_EFFECT_GOLD), ==, 0);

	/* a new game reads the overlays again (the mod is back) */
	lf_vfs_add_overlay(vfs, lower, "moth-lower");
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	bc = content(f);
	g_assert_nonnull(lf_content_catalogue_find_sigil_set(lf_big_content_get_catalogue(bc), "moth-veil"));
	g_assert_null(lf_content_catalogue_find_super_dungeon(lf_big_content_get_catalogue(bc), "moth-cellar"));

	/* a broken file: a warning, the built-in catalogue plays, the error says which */
	g_assert_true(g_file_set_contents(lower_file, "version: 1\nsea-serpents: [ { id: x } ]\n", -1, &error));
	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*big-content.yaml*");
	g_assert_false(lf_big_content_refresh_catalogue(bc, &error));
	g_test_assert_expected_messages();
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_true(lf_big_content_get_catalogue(bc) == lf_content_catalogue_get_builtin());
	lf_vfs_remove_overlays(vfs, "moth-lower");
	g_unlink(file);
	g_unlink(lower_file);
	g_rmdir(mod);
	g_rmdir(lower);
}

static void
test_realm_news(
	Fx            *f,
	gconstpointer  data
){
	g_autofree gchar *room = NULL;
	g_autofree gchar *name = NULL;
	LfBigContent *bc;
	Spy spy;
	guint hook;
	gulong announce;
	gulong message;
	gdouble x;
	gdouble z;
	guint health;
	guint max;

	(void)data;
	bc = content(f);
	spy_start(f, &spy, &hook, &announce, &message);
	/* nothing from the realm: no serpent */
	g_assert_false(lf_big_content_get_realm_serpent(bc, NULL, NULL, NULL, NULL, NULL, NULL));

	/* it rises: placed, named, announced (online the herald hears it, the line is not doubled) */
	lf_content_game_event(f->session, NULL, "serpent-risen",
	                      "serpent=tide-wyrm;name=The Tide Wyrm;room=exterior:300,150;x=35.0;z=-12.5;health=2400;"
	                      "max=2400;phase=rising;expires=99", 2400);
	g_assert_true(lf_big_content_get_realm_serpent(bc, &room, &name, &x, &z, &health, &max));
	g_assert_cmpstr(room, ==, "exterior:300,150");
	g_assert_cmpstr(name, ==, "The Tide Wyrm");
	g_assert_cmpfloat_with_epsilon(x, 35.0, 1e-9);
	g_assert_cmpfloat_with_epsilon(z, -12.5, 1e-9);
	g_assert_cmpuint(health, ==, 2400);
	g_assert_cmpuint(max, ==, 2400);
	g_assert_cmpuint(spy.announced, ==, 1);
	g_assert_cmpstr(lf_big_content_get_last_announcement(bc), ==, "The Tide Wyrm rises from the water beside you!");
	/* its state every second: it moved, it is hurt and enraged */
	lf_content_game_event(f->session, NULL, "serpent-state",
	                      "serpent=tide-wyrm;name=The Tide Wyrm;room=exterior:300,150;x=40.0;z=-10.0;health=700;"
	                      "max=2400;phase=enraged", 700);
	g_clear_pointer(&room, g_free);
	g_clear_pointer(&name, g_free);
	g_assert_true(lf_big_content_get_realm_serpent(bc, NULL, NULL, &x, NULL, &health, NULL));
	g_assert_cmpfloat_with_epsilon(x, 40.0, 1e-9);
	g_assert_cmpuint(health, ==, 700);
	/* a harpoon's answer */
	lf_content_game_event(f->session, NULL, "serpent-hit", "health=650;max=2400", 50);
	g_assert_true(lf_big_content_get_realm_serpent(bc, NULL, NULL, NULL, NULL, &health, NULL));
	g_assert_cmpuint(health, ==, 650);
	/* slain: gone from view, the herald hears it */
	lf_content_game_event(f->session, NULL, "serpent-over", "The Tide Wyrm", 1);
	g_assert_false(lf_big_content_get_realm_serpent(bc, NULL, NULL, NULL, NULL, NULL, NULL));
	g_assert_cmpuint(spy.announced, ==, 2);
	/* a dive takes it away too */
	lf_content_game_event(f->session, NULL, "serpent-state",
	                      "serpent=tide-wyrm;name=The Tide Wyrm;room=exterior:300,150;x=1;z=1;health=9;max=9;"
	                      "phase=surfaced", 9);
	g_assert_true(lf_big_content_get_realm_serpent(bc, NULL, NULL, NULL, NULL, NULL, NULL));
	lf_content_game_event(f->session, NULL, "serpent-gone", "The Tide Wyrm", 0);
	g_assert_false(lf_big_content_get_realm_serpent(bc, NULL, NULL, NULL, NULL, NULL, NULL));

	/* an Elite Gate and a finished run: the herald */
	lf_content_game_event(f->session, NULL, "elite-open", "grade=ember-gate;name=Ember Gate", 8);
	g_assert_cmpuint(spy.announced, ==, 3);
	g_assert_nonnull(strstr(lf_big_content_get_last_announcement(bc), "Ember Gate"));
	lf_content_game_event(f->session, NULL, "run-complete", "gold=10", 10);
	g_assert_cmpuint(spy.announced, ==, 4);
	spy_stop(f, &spy, hook, announce, message);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

#define ADD(path, func) g_test_add(path, Fx, NULL, fx_setup, func, fx_teardown)
	ADD("/big-content/off", test_off);
	ADD("/big-content/effects", test_effects);
	ADD("/big-content/points-and-respec", test_points_and_respec);
	ADD("/big-content/rewards", test_rewards);
	ADD("/big-content/super-dungeon", test_super_dungeon);
	ADD("/big-content/elite-gate", test_elite_gate);
	ADD("/big-content/elite-scheduler", test_elite_scheduler);
	ADD("/big-content/session-source-wing", test_session_source_wing);
	ADD("/big-content/save-state", test_save_state);
	ADD("/big-content/save-refusals", test_save_refusals);
	ADD("/big-content/command", test_command);
	ADD("/big-content/script", test_bigcontent_script);
	ADD("/big-content/mod-overlay", test_mod_overlay);
	ADD("/big-content/realm-news", test_realm_news);
#undef ADD

	return g_test_run();
}
