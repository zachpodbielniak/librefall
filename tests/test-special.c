/*
 * test-special.c - artifacts, Daedra summoning, vampirism and lycanthropy gameplay
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M9 lane special (U9.3, M11 U11.2).  Hermetic: a temporary ARENA2 of the
 * session, M3 and M5 fixtures plus the lane's own synthetic files (a
 * MAGIC.DEF of 23 invented artifacts, SPELLS.STD with the curse spells'
 * ids, a FACTION.TXT whose province of region 0 belongs to the Haarvenu,
 * a TEXT.RSC with the Daedra records, a looping FLC for Hircine).  The
 * session clock is moved by hand; every roll draws from the session's
 * seeded random source.  All names and texts are invented.
 */

#include <librefall.h>

#include <string.h>

#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m4.h"
#include "fixtures/lf-test-m5.h"
#include "fixtures/lf-test-writer.h"

/* the lane's headers are not in the umbrella header yet */
#include "magic/effects/lf-effects-c-private.h"
#include "magic/effects/lf-effects-special-private.h"

/* the synthetic MAGIC.DEF: one regular item, then the 23 artifacts */
#define TS_REGULAR_TEMPLATES (1)

/* FACTION.TXT: region 0's province (Haarvenu); the Glenmoril witches */
#define TS_PROVINCE_ID     (201)
#define TS_PROVINCE_CLAN   (151)

/* the curse spells (diseases.yaml): common, Lyrezi, Haarvenu, shapechange */
static const guint8 curse_spell_ids[] = { 4, 90, 91, 23, 6, 20, 33, 92 };

/* ------------------------------------------------------------------ */
/* fixture files                                                        */

static void
write_file(
	const gchar *arena2,
	const gchar *name,
	GBytes      *bytes
){
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;

	path = g_build_filename(arena2, name, NULL);
	g_assert_true(g_file_set_contents(path, (const gchar *)g_bytes_get_data(bytes, NULL),
	                                  (gssize)g_bytes_get_size(bytes), &error));
	g_assert_no_error(error);
}

/* one 62-byte MAGIC.DEF template with one enchantment */
static void
magic_template(
	GByteArray  *b,
	const gchar *name,
	guint8       type,
	gint8        enchantment,
	gint8        param
){
	guint i;

	lf_tw_fixed(b, name, 32);
	lf_tw_u8(b, type);
	lf_tw_u8(b, 3);           /* group and index of the M5 fixture's relic */
	lf_tw_u8(b, 1);
	for (i = 0; i < LF_MAGIC_ITEM_ENCHANTMENT_COUNT; i++) {
		lf_tw_u8(b, i == 0 ? (guint8)enchantment : 0xff);
		lf_tw_u8(b, i == 0 ? (guint8)param : 0xff);
	}
	lf_tw_i16(b, 30);         /* uses */
	lf_tw_i32(b, 9000);       /* value */
	lf_tw_u8(b, 2);           /* material */
}

/*
 * MAGIC.DEF: a regular ring, then artifact n named "Invented Artifact n";
 * artifacts 0 .. 9 carry their special effect, the others cast a heal
 */
static GBytes *
artifacts_magic_def(void)
{
	GByteArray *b;
	guint i;

	b = g_byte_array_new();
	lf_tw_i32(b, TS_REGULAR_TEMPLATES + LF_ARTIFACT_COUNT);
	magic_template(b, "Invented Ring", LF_MAGIC_ITEM_TYPE_REGULAR,
	               LF_ENCHANTMENT_TYPE_CAST_WHEN_USED, LF_TM5_SPELL_BALM);
	for (i = 0; i < LF_ARTIFACT_COUNT; i++) {
		g_autofree gchar *name = g_strdup_printf("Invented Artifact %u", i);

		if (i < 10)
			magic_template(b, name, LF_MAGIC_ITEM_TYPE_ARTIFACT_CLASS1,
			               LF_ENCHANTMENT_TYPE_SPECIAL_ARTIFACT_EFFECT, (gint8)i);
		else
			magic_template(b, name, LF_MAGIC_ITEM_TYPE_ARTIFACT_CLASS2,
			               LF_ENCHANTMENT_TYPE_CAST_WHEN_USED, LF_TM5_SPELL_BALM);
	}
	return g_byte_array_free_to_bytes(b);
}

/* SPELLS.STD: the M5 fixture's spells plus the curse spells (heals) */
static GBytes *
curse_spells_std(void)
{
	g_autoptr(GBytes) base = NULL;
	GByteArray *b;
	guint i;

	base = lf_tm5_spells_std();
	b = g_byte_array_new();
	lf_tw_bytes(b, g_bytes_get_data(base, NULL), g_bytes_get_size(base));
	for (i = 0; i < G_N_ELEMENTS(curse_spell_ids); i++) {
		g_autofree gchar *name = g_strdup_printf("!Invented Curse %u", curse_spell_ids[i]);

		lf_tm5_spell_record(b, name, curse_spell_ids[i], 4, 0, 10, 8, -1, -1, 3, 2);
	}
	return g_byte_array_free_to_bytes(b);
}

/* FACTION.TXT (regions 1-based, as the file stores them): region 0's
 * province with its vampire clan, region 2's without one */
static GBytes *
faction_txt(void)
{
	static const gchar text[] =
		"; invented factions for the lane test\r\n"
		"#201\r\n"
		"\tname: Province of Testing\r\n"
		"\ttype: 7\r\n"
		"\tregion: 1\r\n"
		"\tvam: 151\r\n"
		"#202\r\n"
		"\tname: Other Province\r\n"
		"\ttype: 7\r\n"
		"\tregion: 3\r\n"
		"\tvam: 0\r\n"
		"#419\r\n"
		"\tname: Invented Witches\r\n"
		"\ttype: 8\r\n"
		"\tregion: 1\r\n";

	return g_bytes_new_static(text, sizeof(text) - 1);
}

/* TEXT.RSC: record 482 (one line), 480 (three sub-records), 401 */
static GBytes *
daedra_text_rsc(void)
{
	static const struct {
		guint16      id;
		const gchar *text;
	} records[] = {
		{ 401, "Invented: you wake." },
		{ 480, "Invented: not today one.\xffInvented: not today two.\xffInvented: not today three." },
		{ 482, "Invented: we met before,\xfc%pcn." }
	};
	GByteArray *b;
	guint32 offset;
	guint i;

	b = g_byte_array_new();
	lf_tw_u16(b, (guint16)((G_N_ELEMENTS(records) + 1) * 6));
	offset = 2 + (G_N_ELEMENTS(records) + 1) * 6;
	for (i = 0; i < G_N_ELEMENTS(records); i++) {
		lf_tw_u16(b, records[i].id);
		lf_tw_u32(b, offset);
		offset += (guint32)strlen(records[i].text) + 1;
	}
	lf_tw_u16(b, 0xffff);
	lf_tw_u32(b, 0);
	for (i = 0; i < G_N_ELEMENTS(records); i++) {
		lf_tw_bytes(b, records[i].text, strlen(records[i].text));
		lf_tw_u8(b, 0xfe);
	}
	return g_byte_array_free_to_bytes(b);
}

/* ------------------------------------------------------------------ */
/* the world                                                            */

typedef struct {
	LfTsWorld        world;
	LfSession       *session;
	LfMagic         *magic;
	LfWorldTime     *clock;
	LfPlayer        *player;
	LfEffectManager *manager;
	LfCurses        *curses;
	GPtrArray       *videos;     /* video-requested names */
	GArray          *texts;      /* text-requested ids */
	GPtrArray       *quests;     /* quest-requested names ("" for guild quests) */
	guint            transformed;
	guint            cured;
} Fx;

static void
on_video(
	LfCurses    *curses,
	const gchar *name,
	gpointer     user_data
){
	(void)curses;
	g_ptr_array_add(((Fx *)user_data)->videos, g_strdup(name));
}

static void
on_text(
	LfCurses *curses,
	gint      record,
	gpointer  user_data
){
	(void)curses;
	g_array_append_val(((Fx *)user_data)->texts, record);
}

static void
on_quest(
	LfCurses    *curses,
	const gchar *name,
	gint         faction,
	gboolean     is_cure,
	gpointer     user_data
){
	(void)curses;
	(void)faction;
	(void)is_cure;
	g_ptr_array_add(((Fx *)user_data)->quests, g_strdup(name != NULL ? name : ""));
}

static void
on_cured(
	LfCurses *curses,
	LfCurse   curse,
	gpointer  user_data
){
	(void)curses;
	(void)curse;
	((Fx *)user_data)->cured++;
}

static void
on_transformed(
	LfCurses *curses,
	LfCurse   curse,
	gpointer  user_data
){
	(void)curses;
	(void)curse;
	((Fx *)user_data)->transformed++;
}

/* a session with the lane's data; the player at the dungeon cell (region 0) */
static void
fx_init(Fx *fx)
{
	g_autoptr(GBytes) magic_def = NULL;
	g_autoptr(GBytes) spells = NULL;
	g_autoptr(GBytes) factions = NULL;
	g_autoptr(GBytes) text = NULL;
	g_autoptr(GBytes) flc = NULL;
	g_autoptr(LfMagicDef) def = NULL;
	g_autoptr(LfSpellsStd) standard = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;

	lf_ts_world_setup(&fx->world);
	lf_tm_add_m3_data(fx->world.arena2);
	lf_tm5_add_m5_data(fx->world.arena2);
	magic_def = artifacts_magic_def();
	write_file(fx->world.arena2, "MAGIC.DEF", magic_def);
	spells = curse_spells_std();
	write_file(fx->world.arena2, "SPELLS.STD", spells);
	factions = faction_txt();
	write_file(fx->world.arena2, "FACTION.TXT", factions);
	text = daedra_text_rsc();
	write_file(fx->world.arena2, "TEXT.RSC", text);
	flc = lf_tm4_flc();
	write_file(fx->world.arena2, "HIRCINE.FLC", flc);

	fx->session = lf_ts_world_new_session(&fx->world);
	fx->magic = lf_session_get_magic(fx->session);
	fx->clock = lf_session_get_world_time(fx->session);
	g_assert_nonnull(fx->magic);
	g_assert_nonnull(fx->clock);

	/* the session read the M5 files at creation: give it the lane's */
	def = lf_magic_def_new_from_bytes(magic_def, &error);
	g_assert_no_error(error);
	lf_magic_set_magic_def(fx->magic, def);
	standard = lf_spells_std_new_from_bytes(spells, &error);
	g_assert_no_error(error);
	lf_magic_set_spells(fx->magic, standard);

	/* the keeper first, then a new game: Castle Test's dungeon, region 0 */
	fx->curses = lf_curses_get_for_session(fx->session);
	options = lf_new_game_options_new_from_config(fx->world.config);
	g_assert_true(lf_new_game_start(fx->session, options, &error));
	g_assert_no_error(error);
	fx->player = lf_session_get_player(fx->session);
	fx->manager = lf_entity_get_effects(LF_ENTITY(fx->player));

	lf_entity_set_level(LF_ENTITY(fx->player), 5);
	lf_entity_set_max_health(LF_ENTITY(fx->player), 200);
	lf_entity_set_health(LF_ENTITY(fx->player), 200);
	lf_magic_reset_round_clock(fx->magic, fx->clock);

	fx->videos = g_ptr_array_new_with_free_func(g_free);
	fx->texts = g_array_new(FALSE, FALSE, sizeof(gint));
	fx->quests = g_ptr_array_new_with_free_func(g_free);
	fx->transformed = 0;
	fx->cured = 0;
	g_signal_connect(fx->curses, "video-requested", G_CALLBACK(on_video), fx);
	g_signal_connect(fx->curses, "text-requested", G_CALLBACK(on_text), fx);
	g_signal_connect(fx->curses, "quest-requested", G_CALLBACK(on_quest), fx);
	g_signal_connect(fx->curses, "transformed", G_CALLBACK(on_transformed), fx);
	g_signal_connect(fx->curses, "cured", G_CALLBACK(on_cured), fx);
}

static void
fx_clear(Fx *fx)
{
	g_signal_handlers_disconnect_by_data(fx->curses, fx);
	g_ptr_array_unref(fx->videos);
	g_array_unref(fx->texts);
	g_ptr_array_unref(fx->quests);
	lf_effects_c_release_replaced();
	g_clear_object(&fx->session);
	lf_ts_world_teardown(&fx->world);
}

/* @minutes of game time pass: the magic rounds run, then the keeper */
static void
fx_advance(
	Fx   *fx,
	guint minutes
){
	lf_world_time_raise_time(fx->clock, (gdouble)minutes * 60.0);
	lf_magic_update(fx->magic, fx->session, 0.0);
	lf_curses_update(fx->curses);
}

/* sets the clock to @hour of the current day */
static void
fx_set_hour(
	Fx   *fx,
	gint  hour
){
	gint now;

	now = lf_world_time_get_hour(fx->clock);
	lf_world_time_raise_time(fx->clock, (gdouble)(((hour - now) + 24) % 24) * 3600.0);
}

/* the number of spellbook spells tagged @tag */
static guint
tagged_spells(
	Fx          *fx,
	const gchar *tag
){
	LfSpellbook *book;
	guint count;
	guint i;

	book = lf_entity_get_spellbook(LF_ENTITY(fx->player));
	count = 0;
	for (i = 0; i < lf_spellbook_get_count(book); i++) {
		if (g_strcmp0(lf_spellbook_get_spell(book, i)->tag, tag) == 0)
			count++;
	}
	return count;
}

/* TRUE when @book has standard spell @id */
static gboolean
knows_spell(
	Fx   *fx,
	gint  id
){
	return lf_spellbook_find_standard(lf_entity_get_spellbook(LF_ENTITY(fx->player)), id) >= 0;
}

/* ------------------------------------------------------------------ */
/* artifacts                                                            */

static void
test_artifact_catalogue(void)
{
	LfEffectRegistry *registry;
	gint i;

	g_assert_cmpstr(lf_artifact_get_key(LF_ARTIFACT_MEHRUNES_RAZOR), ==, "Mehrunes_Razor");
	g_assert_cmpstr(lf_artifact_get_key(LF_ARTIFACT_EBONY_BLADE), ==, "Ebony_Blade");
	g_assert_null(lf_artifact_get_key(LF_ARTIFACT_NONE));
	g_assert_null(lf_artifact_get_key((LfArtifact)LF_ARTIFACT_COUNT));

	/* names: DFU identifiers, nicks, item names, classic spellings */
	g_assert_cmpint(lf_artifact_from_name("Ebony_Mail"), ==, LF_ARTIFACT_EBONY_MAIL);
	g_assert_cmpint(lf_artifact_from_name("ebony-mail"), ==, LF_ARTIFACT_EBONY_MAIL);
	g_assert_cmpint(lf_artifact_from_name("Hircine's Ring"), ==, LF_ARTIFACT_HIRCINE_RING);
	g_assert_cmpint(lf_artifact_from_name("the Mace of Molag Bal"), ==,
	                LF_ARTIFACT_MACE_OF_MOLAG_BAL);
	g_assert_cmpint(lf_artifact_from_name("Ring of Khajiiti"), ==, LF_ARTIFACT_RING_OF_KHAJIIT);
	g_assert_cmpint(lf_artifact_from_name("Masque of Clavicus Vile"), ==,
	                LF_ARTIFACT_MASQUE_OF_CLAVICUS);
	g_assert_cmpint(lf_artifact_from_name("Auriel's Shield"), ==, LF_ARTIFACT_AURIELS_SHIELD);
	g_assert_cmpint(lf_artifact_from_name("Auriel's Bow"), ==, LF_ARTIFACT_AURIELS_BOW);
	g_assert_cmpint(lf_artifact_from_name("Skeleton's Key"), ==, LF_ARTIFACT_SKELETONS_KEY);
	g_assert_cmpint(lf_artifact_from_name("Wabbajack"), ==, LF_ARTIFACT_WABBAJACK);
	g_assert_cmpint(lf_artifact_from_name("nothing at all"), ==, LF_ARTIFACT_NONE);
	g_assert_cmpint(lf_artifact_from_name(""), ==, LF_ARTIFACT_NONE);
	g_assert_cmpint(lf_artifact_from_name(NULL), ==, LF_ARTIFACT_NONE);

	/* every artifact's own power is a registered Special effect */
	registry = lf_effect_registry_get_default();
	for (i = 0; i < LF_ARTIFACT_COUNT; i++) {
		const gchar *key;

		key = lf_artifact_get_effect_key((LfArtifact)i);
		g_assert_cmpint(lf_artifact_from_name(lf_artifact_get_key((LfArtifact)i)), ==, i);
		if (key == NULL)
			continue;
		g_assert_nonnull(lf_effect_registry_get_template(registry, key));
		g_assert_cmpstr(key, ==, lf_effects_c_artifact_key(i));
	}
	g_assert_null(lf_artifact_get_effect_key(LF_ARTIFACT_HIRCINE_RING));
	g_assert_null(lf_artifact_get_effect_key(LF_ARTIFACT_EBONY_MAIL));
}

/* counts inventory-changed events of reason "reward" */
static gboolean
count_inventory_changed(
	LfHookEvent *event,
	gpointer     user_data
){
	if (g_strcmp0(lf_hook_event_get_string(event, "reason"), "reward") == 0)
		(*(guint *)user_data)++;
	return FALSE;
}

static void
test_artifact_create(void)
{
	g_autoptr(GError) error = NULL;
	LfMagicDef *def;
	Fx fx;
	guint rewards;
	guint handler;
	gint i;

	fx_init(&fx);
	def = lf_magic_get_magic_def(fx.magic);

	/* the n-th artifact template is artifact n */
	for (i = 0; i < LF_ARTIFACT_COUNT; i++) {
		g_autoptr(LfItem) item = NULL;

		g_assert_cmpint(lf_artifacts_get_template_index(def, (LfArtifact)i), ==,
		                TS_REGULAR_TEMPLATES + i);
		item = lf_artifacts_create(fx.session, (LfArtifact)i, &error);
		g_assert_no_error(error);
		g_assert_nonnull(item);
		g_assert_true(lf_item_is_artifact(item));
		g_assert_cmpint(lf_artifacts_get_item_artifact(def, item), ==, i);
	}
	g_assert_cmpint(lf_artifacts_get_template_index(def, LF_ARTIFACT_NONE), ==, -1);
	g_assert_null(lf_artifacts_create(fx.session, LF_ARTIFACT_NONE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* quest rewards by DFU name or by MAGIC.DEF name */
	{
		g_autoptr(LfItem) by_key = NULL;
		g_autoptr(LfItem) by_def = NULL;
		g_autoptr(LfItem) unknown = NULL;

		by_key = lf_artifacts_create_reward(fx.session, "Azuras_Star", &error);
		g_assert_no_error(error);
		g_assert_cmpint(lf_artifacts_get_item_artifact(def, by_key), ==, LF_ARTIFACT_AZURAS_STAR);
		by_def = lf_artifacts_create_reward(fx.session, "invented artifact 12", &error);
		g_assert_no_error(error);
		g_assert_cmpint(lf_artifacts_get_item_artifact(def, by_def), ==, LF_ARTIFACT_AURIELS_BOW);
		unknown = lf_artifacts_create_reward(fx.session, "Invented Ring", &error);
		g_assert_null(unknown);
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
		g_clear_error(&error);
	}

	/* giving: the inventory and its hook */
	rewards = 0;
	handler = lf_hook_bus_connect(fx.world.hooks, LF_HOOK_INVENTORY_CHANGED,
	                              count_inventory_changed, &rewards, NULL,
	                              LF_HOOK_PRIORITY_DEFAULT);
	g_assert_false(lf_artifacts_player_has(fx.session, LF_ARTIFACT_WABBAJACK));
	g_assert_nonnull(lf_artifacts_give(fx.session, LF_ARTIFACT_WABBAJACK, &error));
	g_assert_no_error(error);
	g_assert_true(lf_artifacts_player_has(fx.session, LF_ARTIFACT_WABBAJACK));
	g_assert_false(lf_artifacts_player_has(fx.session, LF_ARTIFACT_CHRYSAMERE));
	g_assert_cmpuint(rewards, ==, 1);
	lf_hook_bus_disconnect(fx.world.hooks, handler);

	/* without MAGIC.DEF nothing is created */
	lf_magic_set_magic_def(fx.magic, NULL);
	g_assert_null(lf_artifacts_create(fx.session, LF_ARTIFACT_WABBAJACK, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	fx_clear(&fx);
}

static void
test_artifact_oghma(void)
{
	LfProgression *progression;
	Fx fx;
	gint before;

	fx_init(&fx);
	progression = lf_session_get_progression(fx.session);
	g_assert_nonnull(progression);
	/* one tick first: the progression rewards the fixture's level 5 */
	lf_session_step(fx.session, 1.0 / 60.0);
	before = lf_progression_get_bonus_points(progression);

	/* nothing without the book's mark */
	g_assert_false(lf_artifacts_take_oghma_level_up(fx.session));

	/* the mark the Oghma Infinium's effect sets: 30 points, no level */
	g_object_set_data(G_OBJECT(fx.player), "lf-oghma-level-up", GINT_TO_POINTER(1));
	g_assert_true(lf_artifacts_take_oghma_level_up(fx.session));
	g_assert_cmpint(lf_progression_get_bonus_points(progression), ==,
	                before + LF_ARTIFACT_OGHMA_BONUS_POOL);
	g_assert_cmpint(lf_entity_get_level(LF_ENTITY(fx.player)), ==, 5);
	g_assert_false(lf_artifacts_take_oghma_level_up(fx.session));

	/* the session tick takes it too */
	g_object_set_data(G_OBJECT(fx.player), "lf-oghma-level-up", GINT_TO_POINTER(1));
	lf_session_step(fx.session, 1.0 / 60.0);
	g_assert_null(g_object_get_data(G_OBJECT(fx.player), "lf-oghma-level-up"));
	g_assert_cmpint(lf_progression_get_bonus_points(progression), ==,
	                before + 2 * LF_ARTIFACT_OGHMA_BONUS_POOL);
	fx_clear(&fx);
}

/* ------------------------------------------------------------------ */
/* vampirism and lycanthropy                                            */

static void
test_clans_and_places(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfFactionFile) factions = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfLocation) cemetery = NULL;
	Fx fx;

	bytes = faction_txt();
	factions = lf_faction_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_curses_clan_for_region(factions, 0), ==, LF_VAMPIRE_CLAN_HAARVENU);
	/* a province without a clan, an unknown region, no file: the Lyrezi */
	g_assert_cmpint(lf_curses_clan_for_region(factions, 2), ==, LF_VAMPIRE_CLAN_LYREZI);
	g_assert_cmpint(lf_curses_clan_for_region(factions, 40), ==, LF_VAMPIRE_CLAN_LYREZI);
	g_assert_cmpint(lf_curses_clan_for_region(NULL, 0), ==, LF_VAMPIRE_CLAN_LYREZI);
	g_assert_cmpint(lf_curses_clan_for_region(factions, -1), ==, LF_VAMPIRE_CLAN_LYREZI);
	g_assert_cmpstr(lf_vampire_clan_get_name(LF_VAMPIRE_CLAN_SELENU), ==, "Selenu");
	g_assert_null(lf_vampire_clan_get_name(LF_VAMPIRE_CLAN_NONE));

	/* the fixture's regions have no cemetery */
	fx_init(&fx);
	random = lf_random_new(3);
	cemetery = lf_curses_pick_cemetery(lf_world_get_maps(lf_session_get_world(fx.session)), 0,
	                                   random);
	g_assert_null(cemetery);
	g_assert_null(lf_curses_pick_cemetery(lf_world_get_maps(lf_session_get_world(fx.session)),
	                                      -1, random));
	fx_clear(&fx);
}

/* a vampirism infection runs its course to a Haarvenu vampire */
static void
test_vampire_infection(void)
{
	Fx fx;
	guint i;

	fx_init(&fx);
	g_assert_cmpint(lf_curses_get_stage(fx.manager), ==, LF_CURSE_STAGE_NONE);
	g_assert_true(lf_curses_infect(fx.manager, LF_CURSE_VAMPIRE));
	g_assert_cmpint(lf_curses_get_infection(fx.manager), ==, LF_CURSE_VAMPIRE);
	g_assert_cmpint(lf_curses_get_stage(fx.manager), ==, LF_CURSE_STAGE_INFECTED);
	lf_curses_update(fx.curses);
	g_assert_cmpint(lf_curses_get_infection_region(fx.curses), ==, 0);
	g_assert_cmpuint(fx.videos->len, ==, 0);

	/* a day later: the dream, once */
	fx_advance(&fx, 1440);
	g_assert_cmpint(lf_curses_get_stage(fx.manager), ==, LF_CURSE_STAGE_DREAMED);
	g_assert_cmpuint(fx.videos->len, ==, 1);
	g_assert_cmpstr(g_ptr_array_index(fx.videos, 0), ==, LF_CURSES_VIDEO_VAMPIRE_DREAM);
	fx_advance(&fx, 60);
	g_assert_cmpuint(fx.videos->len, ==, 1);

	/* three more days: the curse, the clan of the region, the scene */
	for (i = 0; i < 4 && fx.transformed == 0; i++)
		fx_advance(&fx, 1440);
	g_assert_cmpuint(fx.transformed, ==, 1);
	g_assert_cmpint(lf_curses_get_curse(fx.manager), ==, LF_CURSE_VAMPIRE);
	g_assert_cmpint(lf_curses_get_stage(fx.manager), ==, LF_CURSE_STAGE_CURSED);
	g_assert_cmpint(lf_curses_get_vampire_clan(fx.manager), ==, LF_VAMPIRE_CLAN_HAARVENU);
	g_assert_cmpuint(fx.videos->len, ==, 2);
	g_assert_cmpstr(g_ptr_array_index(fx.videos, 1), ==, LF_CURSES_VIDEO_VAMPIRE_DEATH);
	g_assert_cmpuint(fx.texts->len, ==, 1);
	g_assert_cmpint(g_array_index(fx.texts, gint, 0), ==, LF_CURSES_TEXT_DEATH_IS_NOT_ETERNAL);

	/* the spells: common and Haarvenu's, not the Lyrezi's */
	g_assert_true(knows_spell(&fx, 4));
	g_assert_true(knows_spell(&fx, 90));
	g_assert_true(knows_spell(&fx, 91));
	g_assert_true(knows_spell(&fx, 20));
	g_assert_true(knows_spell(&fx, 33));
	g_assert_false(knows_spell(&fx, 23));
	g_assert_false(knows_spell(&fx, 6));
	g_assert_cmpuint(tagged_spells(&fx, LF_EFFECTS_C_VAMPIRE_SPELL_TAG), ==, 5);

	/* nothing more happens on later ticks */
	fx_advance(&fx, 60);
	g_assert_cmpuint(fx.transformed, ==, 1);
	g_assert_cmpuint(fx.videos->len, ==, 2);

	/* the cure: gone at the next round, the spells too, the clan remembered */
	g_assert_true(lf_curses_cure_player(fx.curses));
	fx_advance(&fx, 2);
	g_assert_cmpint(lf_curses_get_curse(fx.manager), ==, LF_CURSE_NONE);
	g_assert_cmpuint(tagged_spells(&fx, LF_EFFECTS_C_VAMPIRE_SPELL_TAG), ==, 0);
	g_assert_cmpint(lf_curses_get_previous_clan(fx.curses), ==, LF_VAMPIRE_CLAN_HAARVENU);
	g_assert_cmpuint(fx.cured, ==, 1);
	g_assert_false(lf_curses_cure_player(fx.curses));
	fx_clear(&fx);
}

/* a werewolf infection: the dream, then the curse and the shapechange */
static void
test_lycanthrope_infection(void)
{
	Fx fx;
	guint i;

	fx_init(&fx);
	g_assert_true(lf_curses_infect(fx.manager, LF_CURSE_WEREBOAR));
	lf_curses_update(fx.curses);
	fx_advance(&fx, 1440);
	g_assert_cmpuint(fx.videos->len, ==, 1);
	g_assert_cmpstr(g_ptr_array_index(fx.videos, 0), ==, LF_CURSES_VIDEO_LYCANTHROPE_DREAM);
	for (i = 0; i < 4 && fx.transformed == 0; i++)
		fx_advance(&fx, 1440);
	g_assert_cmpuint(fx.transformed, ==, 1);
	g_assert_cmpint(lf_curses_get_curse(fx.manager), ==, LF_CURSE_WEREBOAR);
	g_assert_true(knows_spell(&fx, 92));
	g_assert_cmpuint(tagged_spells(&fx, LF_EFFECTS_C_LYCANTHROPY_SPELL_TAG), ==, 1);
	/* no death, no cemetery for lycanthropes */
	g_assert_cmpuint(fx.videos->len, ==, 1);
	g_assert_cmpuint(fx.texts->len, ==, 0);

	/* an infection over a curse does not take */
	g_assert_false(lf_curses_infect(fx.manager, LF_CURSE_VAMPIRE));
	fx_clear(&fx);
}

static void
test_vampire_rules(void)
{
	g_autoptr(LfRandom) random = NULL;
	const gchar *file;
	gint rect[4];
	gint record;
	gint sound;
	Fx fx;

	fx_init(&fx);
	g_assert_false(lf_curses_make_cursed(fx.manager, LF_CURSE_NONE, LF_VAMPIRE_CLAN_NONE));
	g_assert_true(lf_curses_make_cursed(fx.manager, LF_CURSE_VAMPIRE, LF_VAMPIRE_CLAN_SELENU));
	g_assert_cmpint(lf_curses_get_vampire_clan(fx.manager), ==, LF_VAMPIRE_CLAN_SELENU);
	g_assert_cmpuint(tagged_spells(&fx, LF_EFFECTS_C_VAMPIRE_SPELL_TAG), ==, 3);
	g_assert_false(lf_curses_make_cursed(fx.manager, LF_CURSE_WEREWOLF, LF_VAMPIRE_CLAN_NONE));

	/* the transformation scene belongs to infections only */
	lf_curses_update(fx.curses);
	g_assert_cmpuint(fx.transformed, ==, 1);
	g_assert_cmpuint(fx.videos->len, ==, 0);

	/* another clan: its spells replace the old ones */
	g_assert_true(lf_curses_set_vampire_clan(fx.manager, LF_VAMPIRE_CLAN_LYREZI));
	g_assert_true(knows_spell(&fx, 23));
	g_assert_true(knows_spell(&fx, 6));
	g_assert_cmpuint(tagged_spells(&fx, LF_EFFECTS_C_VAMPIRE_SPELL_TAG), ==, 5);
	g_assert_false(lf_curses_set_vampire_clan(fx.manager, LF_VAMPIRE_CLAN_NONE));

	/* thirst: rest refused after a day without feeding */
	g_assert_true(lf_curses_is_sated(fx.manager));
	g_assert_cmpint(lf_curses_check_rest(fx.manager), ==, LF_CURSE_REFUSAL_NONE);
	fx_advance(&fx, 1500);
	g_assert_false(lf_curses_is_sated(fx.manager));
	g_assert_cmpint(lf_curses_check_rest(fx.manager), ==, LF_CURSE_REFUSAL_NOT_SATED);
	g_assert_null(lf_curses_refusal_message(LF_CURSE_REFUSAL_NOT_SATED));
	lf_curses_feed(fx.manager);
	g_assert_cmpint(lf_curses_check_rest(fx.manager), ==, LF_CURSE_REFUSAL_NONE);

	/* fast travel: by night only */
	fx_set_hour(&fx, 12);
	g_assert_cmpint(lf_curses_check_fast_travel(fx.manager, fx.clock), ==,
	                LF_CURSE_REFUSAL_SUNLIGHT);
	g_assert_nonnull(lf_curses_refusal_message(LF_CURSE_REFUSAL_SUNLIGHT));
	fx_set_hour(&fx, 23);
	g_assert_cmpint(lf_curses_check_fast_travel(fx.manager, fx.clock), ==, LF_CURSE_REFUSAL_NONE);
	g_assert_cmpint(lf_curses_check_fast_travel(fx.manager, NULL), ==, LF_CURSE_REFUSAL_NONE);

	/* the compound race */
	g_assert_cmpstr(lf_curses_get_race_name(fx.manager), ==, "Vampire");
	g_assert_true(lf_curses_get_head_image(fx.manager, LF_RACE_BRETON, LF_MOBILE_GENDER_MALE,
	                                       &file, &record));
	g_assert_cmpstr(file, ==, "VAMP00I0.CIF");
	g_assert_cmpint(record, ==, 8);
	g_assert_true(lf_curses_get_head_image(fx.manager, LF_RACE_ARGONIAN, LF_MOBILE_GENDER_FEMALE,
	                                       &file, &record));
	g_assert_cmpint(record, ==, 7);
	g_assert_true(lf_curses_get_paper_doll_background(fx.manager, &file, rect));
	g_assert_cmpstr(file, ==, "SCBG08I0.IMG");
	g_assert_cmpint(rect[0], ==, 8);
	g_assert_cmpint(rect[3], ==, 184);
	g_assert_false(lf_curses_suppresses_paper_doll(fx.manager));
	g_assert_cmpint(lf_curses_get_weapon_type(fx.manager, LF_WEAPON_TYPE_MELEE), ==,
	                LF_WEAPON_TYPE_MELEE);

	/* the voice of a hit: a vampire's bark or attack */
	random = lf_random_new(11);
	sound = lf_curses_roll_attack_sound(fx.manager, LF_MOBILE_GENDER_FEMALE, random);
	g_assert_true(sound == lf_sound_clip_from_name("enemy-female-vampire-bark") ||
	              sound == lf_sound_clip_from_name("enemy-female-vampire-attack"));
	g_assert_cmpint(sound, >, 0);
	fx_clear(&fx);
}

static void
test_lycanthrope_rules(void)
{
	g_autoptr(LfRandom) random = NULL;
	const gchar *file;
	gint rect[4];
	gint record;
	gint sounds;
	guint i;
	Fx fx;

	fx_init(&fx);
	g_assert_true(lf_curses_make_cursed(fx.manager, LF_CURSE_WEREWOLF, LF_VAMPIRE_CLAN_NONE));
	g_assert_cmpint(lf_curses_get_curse(fx.manager), ==, LF_CURSE_WEREWOLF);
	g_assert_true(knows_spell(&fx, 92));
	g_assert_cmpstr(lf_curses_get_race_name(fx.manager), ==, "Werewolf");

	/* human form: nothing suppressed, the normal head */
	g_assert_false(lf_curses_is_transformed(fx.manager));
	g_assert_cmpint(lf_curses_check_inventory(fx.manager), ==, LF_CURSE_REFUSAL_NONE);
	g_assert_false(lf_curses_get_head_image(fx.manager, LF_RACE_NORD, LF_MOBILE_GENDER_MALE,
	                                        &file, &record));
	g_assert_false(lf_curses_get_paper_doll_background(fx.manager, &file, rect));
	random = lf_random_new(5);
	g_assert_cmpint(lf_curses_roll_attack_sound(fx.manager, LF_MOBILE_GENDER_MALE, random), ==, -1);

	/* the beast, its claws out at once */
	lf_player_set_weapon_ready(fx.player, FALSE);
	g_assert_true(lf_curses_shapechange(fx.manager, TRUE));
	g_assert_true(lf_curses_is_transformed(fx.manager));
	g_assert_true(lf_player_is_weapon_ready(fx.player));
	g_assert_cmpint(lf_curses_check_inventory(fx.manager), ==, LF_CURSE_REFUSAL_SHAPECHANGED);
	g_assert_cmpint(lf_curses_check_talk(fx.manager), ==, LF_CURSE_REFUSAL_SHAPECHANGED);
	g_assert_true(lf_curses_suppresses_crime(fx.manager));
	g_assert_true(lf_curses_suppresses_population(fx.manager));
	g_assert_true(lf_curses_suppresses_combat_voices(fx.manager));
	g_assert_true(lf_curses_suppresses_paper_doll(fx.manager));
	g_assert_cmpint(lf_curses_get_weapon_type(fx.manager, LF_WEAPON_TYPE_LONG_BLADE), ==,
	                LF_WEAPON_TYPE_WERECREATURE);
	g_assert_true(lf_curses_get_head_image(fx.manager, LF_RACE_NORD, LF_MOBILE_GENDER_MALE,
	                                       &file, &record));
	g_assert_cmpstr(file, ==, "WERE01I0.IMG");
	g_assert_true(lf_curses_get_paper_doll_background(fx.manager, &file, rect));
	g_assert_cmpstr(file, ==, "WOLF00I0.IMG");
	g_assert_cmpint(lf_curses_check_rest(fx.manager), ==, LF_CURSE_REFUSAL_NONE);

	/* about 28% of the beast's hits have a voice (10%, then 20% of the rest) */
	sounds = 0;
	for (i = 0; i < 400; i++) {
		gint sound;

		sound = lf_curses_roll_attack_sound(fx.manager, LF_MOBILE_GENDER_MALE, random);
		if (sound >= 0) {
			g_assert_true(sound == lf_sound_clip_from_name("enemy-werewolf-attack") ||
			              sound == lf_sound_clip_from_name("enemy-werewolf-bark"));
			sounds++;
		}
	}
	g_assert_cmpint(sounds, >, 60);
	g_assert_cmpint(sounds, <, 180);

	/* back to human form and the cure */
	g_assert_true(lf_curses_shapechange(fx.manager, FALSE));
	g_assert_false(lf_curses_is_transformed(fx.manager));
	g_assert_true(lf_curses_cure(fx.manager));
	fx_advance(&fx, 2);
	g_assert_cmpint(lf_curses_get_curse(fx.manager), ==, LF_CURSE_NONE);
	g_assert_false(lf_curses_shapechange(fx.manager, TRUE));
	g_assert_false(lf_curses_is_transformed(fx.manager));
	fx_clear(&fx);
}

/* counts quest function calls */
static gboolean
count_quest(
	const gchar *name,
	gint         faction_id,
	gboolean     is_cure,
	gpointer     user_data
){
	(void)name;
	(void)faction_id;
	(void)is_cure;
	(*(guint *)user_data)++;
	return TRUE;
}

static void
test_racial_quests(void)
{
	guint started;
	guint i;
	Fx fx;

	/* vampires: the first quest, then guild quests; cure quests apart */
	fx_init(&fx);
	started = 0;
	lf_curses_set_quest_func(fx.curses, count_quest, &started, NULL);
	g_assert_false(lf_curses_roll_quest(fx.curses, FALSE));   /* not cursed */
	g_assert_true(lf_curses_make_cursed(fx.manager, LF_CURSE_VAMPIRE, LF_VAMPIRE_CLAN_KHULARI));
	for (i = 0; i < 64 && fx.quests->len < 2; i++)
		lf_curses_roll_quest(fx.curses, FALSE);
	g_assert_cmpuint(fx.quests->len, ==, 2);
	g_assert_cmpstr(g_ptr_array_index(fx.quests, 0), ==, LF_CURSES_QUEST_VAMPIRE_INITIAL);
	g_assert_cmpstr(g_ptr_array_index(fx.quests, 1), ==, "");
	g_assert_true(lf_effects_c_vampire_started_quest(fx.manager));
	for (i = 0; i < 64 && fx.quests->len < 3; i++)
		lf_curses_roll_quest(fx.curses, TRUE);
	g_assert_cmpuint(fx.quests->len, ==, 3);
	g_assert_cmpstr(g_ptr_array_index(fx.quests, 2), ==, LF_CURSES_QUEST_CURE_VAMPIRISM);
	g_assert_cmpuint(started, ==, 3);
	fx_clear(&fx);

	/* lycanthropes: one cure quest, no racial quest */
	fx_init(&fx);
	g_assert_true(lf_curses_make_cursed(fx.manager, LF_CURSE_WEREBOAR, LF_VAMPIRE_CLAN_NONE));
	for (i = 0; i < 64; i++)
		g_assert_false(lf_curses_roll_quest(fx.curses, FALSE));
	for (i = 0; i < 64; i++)
		lf_curses_roll_quest(fx.curses, TRUE);
	g_assert_cmpuint(fx.quests->len, ==, 1);
	g_assert_cmpstr(g_ptr_array_index(fx.quests, 0), ==, LF_CURSES_QUEST_CURE_LYCANTHROPY);
	fx_clear(&fx);

	/* the clock: 38 and 84 day marks roll during the tick */
	fx_init(&fx);
	g_assert_true(lf_curses_make_cursed(fx.manager, LF_CURSE_VAMPIRE, LF_VAMPIRE_CLAN_NONE));
	lf_curses_update(fx.curses);
	for (i = 0; i < 40; i++) {
		lf_world_time_raise_time(fx.clock, 38.0 * 1440.0 * 60.0);
		lf_curses_feed(fx.manager);
		lf_curses_update(fx.curses);
	}
	g_assert_cmpuint(fx.quests->len, >, 5);
	fx_clear(&fx);
}

static void
test_curses_state(void)
{
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autoptr(GError) error = NULL;
	GVariantBuilder builder;
	Fx fx;

	fx_init(&fx);
	g_assert_true(lf_curses_infect(fx.manager, LF_CURSE_WEREWOLF));
	lf_curses_update(fx.curses);
	g_assert_cmpint(lf_curses_get_infection_region(fx.curses), ==, 0);
	state = lf_curses_save_state(fx.curses);

	/* a wrong type changes nothing */
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "region", g_variant_new_string("zero"));
	bad = g_variant_ref_sink(g_variant_builder_end(&builder));
	g_assert_false(lf_curses_restore_state(fx.curses, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpint(lf_curses_get_infection_region(fx.curses), ==, 0);

	/* an unknown infection key fails too */
	g_clear_pointer(&bad, g_variant_unref);
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "infection", g_variant_new_string("Plague"));
	bad = g_variant_ref_sink(g_variant_builder_end(&builder));
	g_assert_false(lf_curses_restore_state(fx.curses, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* a round trip */
	g_assert_true(lf_curses_restore_state(fx.curses, state, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_curses_get_infection_region(fx.curses), ==, 0);
	fx_clear(&fx);
}

/* the save sections ride along with the session's saves */
static void
test_special_save(void)
{
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	LfDaedraSummoning *summoning;
	LfSaveGame *saves;
	Fx fx;

	fx_init(&fx);
	dir = g_build_filename(g_get_user_data_dir(), "special-saves", NULL);
	g_object_set(fx.world.config, "saves-dir", dir, NULL);
	/* the session owns both since the M7 contract */
	g_assert_true(lf_session_get_curses(fx.session) == lf_curses_get_for_session(fx.session));
	g_assert_true(lf_session_get_daedra_summoning(fx.session) ==
	              lf_daedra_summoning_get_for_session(fx.session));
	options = lf_new_game_options_new_from_config(fx.world.config);
	saves = lf_session_get_save_game(fx.session);
	lf_save_game_set_directory(saves, dir);

	summoning = lf_daedra_summoning_get_for_session(fx.session);
	lf_daedra_summoning_set_summoned(summoning, 16, TRUE);
	lf_daedra_summoning_set_reputation(summoning, 9, 42);
	g_assert_true(lf_curses_infect(fx.manager, LF_CURSE_VAMPIRE));
	lf_session_step(fx.session, 1.0 / 60.0);
	g_assert_cmpint(lf_curses_get_infection_region(fx.curses), ==, 0);
	g_assert_true(lf_save_game_save(saves, "special", LF_SAVE_KIND_MANUAL, NULL, &error));
	g_assert_no_error(error);

	/* forget everything, then load */
	lf_daedra_summoning_reset(summoning);
	lf_curses_cure(fx.manager);
	lf_session_step(fx.session, 1.0 / 60.0);
	g_assert_false(lf_daedra_summoning_was_summoned(summoning, 16));
	g_assert_true(lf_save_game_load(saves, "special", &error));
	g_assert_no_error(error);
	g_assert_true(lf_daedra_summoning_was_summoned(summoning, 16));
	g_assert_cmpint(lf_daedra_summoning_get_reputation(summoning, 9), ==, 42);
	fx.player = lf_session_get_player(fx.session);
	fx.manager = lf_entity_get_effects(LF_ENTITY(fx.player));
	g_assert_cmpint(lf_curses_get_infection(fx.manager), ==, LF_CURSE_VAMPIRE);
	g_assert_cmpint(lf_curses_get_infection_region(fx.curses), ==, 0);

	/* a new game forgets the summonings */
	g_assert_true(lf_new_game_start(fx.session, options, &error));
	g_assert_no_error(error);
	g_assert_false(lf_daedra_summoning_was_summoned(summoning, 16));
	fx_clear(&fx);
}

/* ------------------------------------------------------------------ */
/* Daedra                                                               */

static void
test_daedra_table(void)
{
	const LfDaedra *hircine;
	const LfDaedra *sheogorath;
	g_autoptr(LfDaedra) copy = NULL;
	guint i;

	g_assert_cmpuint(lf_daedra_get_count(), ==, 16);
	hircine = lf_daedra_get(0);
	g_assert_nonnull(hircine);
	g_assert_cmpint(hircine->faction_id, ==, 4);
	g_assert_cmpint(hircine->day_of_year, ==, 155);
	g_assert_cmpstr(hircine->quest, ==, "X0C00Y00");
	g_assert_cmpstr(hircine->video, ==, "HIRCINE.FLC");
	g_assert_cmpint(hircine->bonus, ==, LF_DAEDRA_WEATHER_NONE);
	sheogorath = lf_daedra_get(8);
	g_assert_cmpint(sheogorath->faction_id, ==, 9);
	g_assert_cmpint(sheogorath->bonus, ==, LF_DAEDRA_WEATHER_THUNDER);
	g_assert_null(lf_daedra_get(16));
	for (i = 0; i < lf_daedra_get_count(); i++) {
		g_assert_cmpuint(lf_daedra_get(i)->index, ==, i);
		g_assert_true(g_str_has_suffix(lf_daedra_get(i)->video, ".FLC"));
		g_assert_true(lf_daedra_find_by_faction(lf_daedra_get(i)->faction_id) == lf_daedra_get(i));
		g_assert_true(lf_daedra_find_by_day(lf_daedra_get(i)->day_of_year) == lf_daedra_get(i));
	}
	g_assert_null(lf_daedra_find_by_day(2));
	g_assert_null(lf_daedra_find_by_faction(99));
	copy = lf_daedra_copy(hircine);
	g_assert_cmpstr(copy->video, ==, hircine->video);

	/* formulas */
	g_assert_cmpint(lf_daedra_summoning_cost(10), ==, 190000);
	g_assert_cmpint(lf_daedra_summoning_cost(-5), ==, 205000);
	g_assert_cmpint(lf_daedra_summoning_chance(5, 30), ==, 65);
	g_assert_cmpint(lf_daedra_weather_bonus(hircine, LF_DAEDRA_WEATHER_NONE), ==, 30);
	g_assert_cmpint(lf_daedra_weather_bonus(sheogorath, LF_DAEDRA_WEATHER_RAIN), ==, 0);
	g_assert_cmpint(lf_daedra_weather_bonus(sheogorath, LF_DAEDRA_WEATHER_THUNDER), ==, 30);
	g_assert_cmpint(lf_daedra_weather_bonus(lf_daedra_get(4), LF_DAEDRA_WEATHER_NONE), ==, 0);
	g_assert_cmpint(lf_daedra_weather_bonus(lf_daedra_get(4), LF_DAEDRA_WEATHER_THUNDER), ==, 30);

	/* the foes */
	g_assert_cmpuint(lf_daedra_get_foe_count(), ==, 5);
	g_assert_cmpint(lf_daedra_get_foe(0), ==, 31);
	g_assert_cmpint(lf_daedra_get_foe(4), ==, 25);
	g_assert_cmpint(lf_daedra_get_foe(5), ==, -1);
}

static void
test_daedra_select(void)
{
	LfDaedraSummoner glenmoril = { 419, 8, 22, 0 };
	LfDaedraSummoner coven = { 500, 8, 22, 0 };
	LfDaedraSummoner temple = { 600, 9, 0, 0 };
	LfDaedraSummoning *summoning;
	const LfDaedra *daedra;
	Fx fx;

	fx_init(&fx);
	summoning = lf_daedra_summoning_get_for_session(fx.session);
	g_assert_true(summoning == lf_daedra_summoning_get_for_session(fx.session));
	g_assert_cmpint(lf_daedra_summoning_select(summoning, &glenmoril, 20)->faction_id, ==, 4);

	/* a coven: one Daedra (never Hircine) all day */
	daedra = lf_daedra_summoning_select(summoning, &coven, 20);
	g_assert_nonnull(daedra);
	g_assert_cmpuint(daedra->index, >=, 1);
	g_assert_true(lf_daedra_summoning_select(summoning, &coven, 20) == daedra);

	/* everyone else: the summoning day */
	g_assert_cmpint(lf_daedra_summoning_select(summoning, &temple, 81)->faction_id, ==, 16);
	g_assert_null(lf_daedra_summoning_select(summoning, &temple, 82));
	fx_clear(&fx);
}

static void
on_summoned(
	LfDaedraSummoning    *summoning,
	const LfDaedra       *daedra,
	LfDaedraSummonResult  result,
	gpointer              user_data
){
	(void)summoning;
	(void)daedra;
	(void)result;
	(*(guint *)user_data)++;
}

static void
on_daedra_quest(
	LfDaedraSummoning *summoning,
	const gchar       *quest,
	gint               faction,
	gpointer           user_data
){
	(void)summoning;
	(void)faction;
	g_free(*(gchar **)user_data);
	*(gchar **)user_data = g_strdup(quest);
}

static void
test_daedra_summon(void)
{
	LfDaedraSummoner temple = { 600, 9, 0, 10 };
	LfDaedraSummoner coven = { 500, 8, 22, 10 };
	LfDaedraSummoning *summoning;
	LfEntityManager *entities;
	const LfDaedra *daedra;
	LfDaedraSummonResult result;
	g_autofree gchar *quest = NULL;
	guint summoned;
	guint before;
	guint foes;
	gint cost;
	guint i;
	Fx fx;

	fx_init(&fx);
	summoning = lf_daedra_summoning_get_for_session(fx.session);
	entities = lf_session_get_entities(fx.session);
	summoned = 0;
	g_signal_connect(summoning, "summoned", G_CALLBACK(on_summoned), &summoned);
	g_signal_connect(summoning, "quest-requested", G_CALLBACK(on_daedra_quest), &quest);

	/* no Daedra today, no gold */
	g_assert_cmpint(lf_daedra_summoning_summon(summoning, &temple, 82, LF_DAEDRA_WEATHER_NONE,
	                                           &daedra, &cost), ==, LF_DAEDRA_SUMMON_NOT_TODAY);
	g_assert_cmpint(cost, ==, 190000);
	lf_entity_set_gold(LF_ENTITY(fx.player), 1000);
	g_assert_cmpint(lf_daedra_summoning_summon(summoning, &temple, 81, LF_DAEDRA_WEATHER_NONE,
	                                           &daedra, NULL), ==,
	                LF_DAEDRA_SUMMON_NOT_ENOUGH_GOLD);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(fx.player)), ==, 1000);
	g_assert_cmpuint(summoned, ==, 0);

	/* every Daedra adores the player: the one that answers offers its quest */
	for (i = 0; i < lf_daedra_get_count(); i++)
		lf_daedra_summoning_set_reputation(summoning, lf_daedra_get(i)->faction_id, 100);
	lf_entity_set_gold(LF_ENTITY(fx.player), 500000);
	result = lf_daedra_summoning_summon(summoning, &temple, 81, LF_DAEDRA_WEATHER_NONE, &daedra,
	                                    &cost);
	g_assert_cmpint(result, ==, LF_DAEDRA_SUMMON_OFFERED);
	g_assert_nonnull(daedra);
	g_assert_true(daedra->faction_id == 16 || daedra->faction_id == 9);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(fx.player)), ==, 500000 - 190000);
	g_assert_true(lf_daedra_summoning_was_summoned(summoning, daedra->faction_id));
	g_assert_cmpuint(summoned, ==, 1);

	/* a second time: met before (Azura and Sheogorath both) */
	lf_daedra_summoning_set_summoned(summoning, 16, TRUE);
	lf_daedra_summoning_set_summoned(summoning, 9, TRUE);
	g_assert_cmpint(lf_daedra_summoning_summon(summoning, &temple, 81, LF_DAEDRA_WEATHER_THUNDER,
	                                           NULL, NULL), ==, LF_DAEDRA_SUMMON_SUMMONED_BEFORE);

	/* accepting requests the quest; refusing brings 3 .. 5 hostile foes */
	g_assert_cmpuint(lf_daedra_summoning_answer(summoning, daedra, 600, TRUE), ==, 0);
	g_assert_cmpstr(quest, ==, daedra->quest);
	before = lf_entity_manager_get_count(entities);
	foes = lf_daedra_summoning_answer(summoning, daedra, 600, FALSE);
	g_assert_cmpuint(foes, >=, 3);
	g_assert_cmpuint(foes, <=, 5);
	g_assert_cmpuint(lf_entity_manager_get_count(entities), ==, before + foes);

	/* despised Daedra stay away; a coven's failure brings foes */
	for (i = 0; i < lf_daedra_get_count(); i++)
		lf_daedra_summoning_set_reputation(summoning, lf_daedra_get(i)->faction_id, -200);
	lf_entity_set_gold(LF_ENTITY(fx.player), 500000);
	before = lf_entity_manager_get_count(entities);
	g_assert_cmpint(lf_daedra_summoning_summon(summoning, &temple, 81, LF_DAEDRA_WEATHER_NONE,
	                                           NULL, NULL), ==, LF_DAEDRA_SUMMON_FAILED);
	g_assert_cmpuint(lf_entity_manager_get_count(entities), ==, before);
	g_assert_cmpint(lf_daedra_summoning_summon(summoning, &coven, 81, LF_DAEDRA_WEATHER_NONE,
	                                           NULL, NULL), ==, LF_DAEDRA_SUMMON_FAILED);
	g_assert_cmpuint(lf_entity_manager_get_count(entities), >=, before + 1);
	g_assert_cmpuint(lf_entity_manager_get_count(entities), <=, before + 3);
	g_assert_cmpuint(summoned, ==, 4);

	g_signal_handlers_disconnect_by_data(summoning, &summoned);
	g_signal_handlers_disconnect_by_data(summoning, &quest);
	fx_clear(&fx);
}

static void
test_daedra_state(void)
{
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autoptr(GError) error = NULL;
	LfDaedraSummoner coven = { 500, 8, 22, 0 };
	LfDaedraSummoning *summoning;
	const LfDaedra *daedra;
	GVariantBuilder builder;
	Fx fx;

	fx_init(&fx);
	summoning = lf_daedra_summoning_get_for_session(fx.session);
	daedra = lf_daedra_summoning_select(summoning, &coven, 77);
	lf_daedra_summoning_set_summoned(summoning, 3, TRUE);
	lf_daedra_summoning_set_reputation(summoning, 5, -7);
	state = lf_daedra_summoning_save_state(summoning);

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "summoned", g_variant_new_string("3"));
	bad = g_variant_ref_sink(g_variant_builder_end(&builder));
	g_assert_false(lf_daedra_summoning_restore_state(summoning, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_true(lf_daedra_summoning_was_summoned(summoning, 3));

	lf_daedra_summoning_reset(summoning);
	g_assert_false(lf_daedra_summoning_was_summoned(summoning, 3));
	g_assert_true(lf_daedra_summoning_restore_state(summoning, state, &error));
	g_assert_no_error(error);
	g_assert_true(lf_daedra_summoning_was_summoned(summoning, 3));
	g_assert_cmpint(lf_daedra_summoning_get_reputation(summoning, 5), ==, -7);
	g_assert_true(lf_daedra_summoning_select(summoning, &coven, 77) == daedra);
	fx_clear(&fx);
}

/* a reputation function replaces the service's own values */
static gint
fixed_reputation(
	gint     faction_id,
	gpointer user_data
){
	return faction_id + GPOINTER_TO_INT(user_data);
}

static void
test_daedra_reputation_func(void)
{
	LfDaedraSummoning *summoning;
	Fx fx;

	fx_init(&fx);
	summoning = lf_daedra_summoning_get_for_session(fx.session);
	lf_daedra_summoning_set_reputation(summoning, 4, 9);
	lf_daedra_summoning_set_reputation_func(summoning, fixed_reputation, GINT_TO_POINTER(100),
	                                        NULL);
	g_assert_cmpint(lf_daedra_summoning_get_reputation(summoning, 4), ==, 104);
	lf_daedra_summoning_set_reputation_func(summoning, NULL, NULL, NULL);
	g_assert_cmpint(lf_daedra_summoning_get_reputation(summoning, 4), ==, 9);
	fx_clear(&fx);
}

/* ------------------------------------------------------------------ */
/* the summoned window                                                  */

static void
on_answered(
	LfUiDaedraWindow *window,
	gboolean          accepted,
	gpointer          user_data
){
	(void)window;
	*(gint *)user_data = accepted ? 1 : 0;
}

static void
on_closed(
	LfUiDaedraWindow *window,
	gpointer          user_data
){
	(void)window;
	(*(guint *)user_data)++;
}

static void
test_window_offer(void)
{
	/* quest messages mark centred lines with "<ce>": never shown */
	static const gchar * const offer[] = { "o1", "<ce>o2", "o3", "<ce>o4", "o5", "<ce>o6",
	                                       NULL };
	static const gchar * const accept[] = { "<ce>yes1", NULL };
	static const gchar * const refuse[] = { "no1", "no2", NULL };
	g_autoptr(LfUiDaedraWindow) window = NULL;
	g_autofree gchar *quest = NULL;
	g_autofree gchar *text = NULL;
	LfDaedraSummoning *summoning;
	gint answered;
	guint closed;
	Fx fx;

	fx_init(&fx);
	summoning = lf_daedra_summoning_get_for_session(fx.session);
	g_signal_connect(summoning, "quest-requested", G_CALLBACK(on_daedra_quest), &quest);
	window = lf_ui_daedra_window_new_offer(fx.session, lf_daedra_get(0), 419, offer, accept,
	                                       refuse);
	answered = -1;
	closed = 0;
	g_signal_connect(window, "answered", G_CALLBACK(on_answered), &answered);
	g_signal_connect(window, "closed", G_CALLBACK(on_closed), &closed);

	g_assert_cmpuint(lf_ui_daedra_window_get_chunk_count(window), ==, 2);
	text = lf_ui_daedra_window_get_text(window);
	g_assert_cmpstr(text, ==, "o1\no2\no3\no4");
	g_assert_false(lf_ui_daedra_window_is_waiting(window));
	g_assert_false(lf_ui_daedra_window_key(window, "y"));

	/* the last chunk waits for Y or N; clicks do nothing */
	g_assert_true(lf_ui_daedra_window_click(window));
	g_clear_pointer(&text, g_free);
	text = lf_ui_daedra_window_get_text(window);
	g_assert_cmpstr(text, ==, "o5\no6");
	g_assert_true(lf_ui_daedra_window_is_waiting(window));
	g_assert_false(lf_ui_daedra_window_click(window));
	g_assert_false(lf_ui_daedra_window_key(window, "x"));

	/* Y: the quest, the answer's text, then a click closes */
	g_assert_true(lf_ui_daedra_window_key(window, "Y"));
	g_assert_cmpint(answered, ==, 1);
	g_assert_cmpstr(quest, ==, "X0C00Y00");
	g_clear_pointer(&text, g_free);
	text = lf_ui_daedra_window_get_text(window);
	g_assert_cmpstr(text, ==, "yes1");
	g_assert_false(lf_ui_daedra_window_answer(window, FALSE));
	g_assert_true(lf_ui_daedra_window_key(window, "Enter"));
	g_assert_true(lf_ui_daedra_window_is_closed(window));
	g_assert_cmpuint(closed, ==, 1);
	g_assert_false(lf_ui_daedra_window_click(window));
	g_clear_pointer(&text, g_free);
	text = lf_ui_daedra_window_get_text(window);
	g_assert_cmpstr(text, ==, "");

	g_signal_handlers_disconnect_by_data(summoning, &quest);
	fx_clear(&fx);
}

static void
test_window_text(void)
{
	g_autoptr(LfUiDaedraWindow) window = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_auto(GStrv) lines = NULL;
	g_auto(GStrv) other = NULL;
	gboolean seen[3];
	guint i;
	Fx fx;

	fx_init(&fx);

	/* record 482 with the player's name expanded */
	lines = lf_ui_daedra_window_record_lines(fx.session, LF_DAEDRA_TEXT_SUMMONED_BEFORE, NULL,
	                                         &error);
	g_assert_no_error(error);
	g_assert_nonnull(lines);
	g_assert_cmpuint(g_strv_length(lines), ==, 2);
	g_assert_cmpstr(lines[0], ==, "Invented: we met before,");
	g_assert_null(strstr(lines[1], "%pcn"));

	/* a record of sub-records: each comes up */
	random = lf_random_new(9);
	memset(seen, 0, sizeof(seen));
	for (i = 0; i < 60; i++) {
		g_auto(GStrv) pick = NULL;

		pick = lf_ui_daedra_window_record_lines(fx.session, LF_DAEDRA_TEXT_NOT_TODAY, random,
		                                        &error);
		g_assert_no_error(error);
		g_assert_cmpuint(g_strv_length(pick), ==, 1);
		if (g_str_has_suffix(pick[0], "one."))
			seen[0] = TRUE;
		else if (g_str_has_suffix(pick[0], "two."))
			seen[1] = TRUE;
		else if (g_str_has_suffix(pick[0], "three."))
			seen[2] = TRUE;
	}
	g_assert_true(seen[0] && seen[1] && seen[2]);
	other = lf_ui_daedra_window_record_lines(fx.session, 9999, NULL, &error);
	g_assert_null(other);
	g_assert_nonnull(error);
	g_clear_error(&error);

	/* a text window closes after its last chunk */
	window = lf_ui_daedra_window_new_text(fx.session, lf_daedra_get(0),
	                                      (const gchar * const *)lines);
	g_assert_cmpuint(lf_ui_daedra_window_get_chunk_count(window), ==, 1);
	g_assert_false(lf_ui_daedra_window_is_waiting(window));
	g_assert_false(lf_ui_daedra_window_key(window, "y"));
	g_assert_true(lf_ui_daedra_window_click(window));
	g_assert_true(lf_ui_daedra_window_is_closed(window));
	fx_clear(&fx);
}

static void
test_window_frames(void)
{
	static const gchar * const offer[] = { "o1", NULL };
	static const gchar * const refuse[] = { "no", NULL };
	g_autoptr(LfUiDaedraWindow) window = NULL;
	g_autoptr(LfUiDaedraWindow) second = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(GError) error = NULL;
	LfVideoPlayer *video;
	LfUiFrame *text;
	LfUiFrame *cursor;
	LfEntityManager *entities;
	guint before;
	guint shown;
	guint hidden;
	guint i;
	Fx fx;

	fx_init(&fx);
	ui = lf_ui_manager_new(fx.world.config, fx.world.hooks);
	window = lf_ui_daedra_window_new_offer(fx.session, lf_daedra_get(0), 419, offer, NULL, refuse);
	g_assert_true(lf_ui_daedra_window_attach(window, ui, &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_daedra_window_get_open(ui) == window);
	g_assert_nonnull(lf_ui_manager_get_frame(ui, LF_UI_DAEDRA_WINDOW_NAME));
	g_assert_true(lf_ui_manager_get_focus(ui) ==
	              lf_ui_manager_get_frame(ui, LF_UI_DAEDRA_WINDOW_NAME));
	text = lf_ui_manager_get_frame(ui, LF_UI_DAEDRA_WINDOW_TEXT_NAME);
	cursor = lf_ui_manager_get_frame(ui, LF_UI_DAEDRA_WINDOW_CURSOR_NAME);
	g_assert_cmpstr(lf_ui_font_string_get_text(LF_UI_FONT_STRING(text)), ==, "o1");

	/* a second window waits for the first */
	second = lf_ui_daedra_window_new_text(fx.session, lf_daedra_get(1), offer);
	g_assert_false(lf_ui_daedra_window_attach(second, ui, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);

	/* the FLC loops through the UI's updates; the cursor blinks */
	video = lf_ui_daedra_window_get_video(window);
	g_assert_nonnull(video);
	g_assert_cmpuint(lf_video_player_get_frame_index(video), ==, 0);
	shown = 0;
	hidden = 0;
	for (i = 0; i < 40; i++) {
		lf_ui_manager_update(ui, 0.05);
		if (lf_ui_frame_is_shown(cursor))
			shown++;
		else
			hidden++;
	}
	g_assert_nonnull(lf_ui_daedra_window_get_video(window));
	g_assert_false(lf_video_player_is_finished(lf_ui_daedra_window_get_video(window)));
	g_assert_cmpuint(shown, >, 0);
	g_assert_cmpuint(hidden, >, 0);

	/* N through the UI's key routing: foes, the answer, the close */
	entities = lf_session_get_entities(fx.session);
	before = lf_entity_manager_get_count(entities);
	g_assert_true(lf_ui_manager_key(ui, "n", TRUE));
	g_assert_cmpuint(lf_entity_manager_get_count(entities), >=, before + 3);
	g_assert_cmpstr(lf_ui_font_string_get_text(LF_UI_FONT_STRING(text)), ==, "no");
	g_assert_true(lf_ui_manager_key(ui, "Escape", TRUE));
	g_assert_true(lf_ui_daedra_window_is_closed(window));
	g_assert_null(lf_ui_manager_get_frame(ui, LF_UI_DAEDRA_WINDOW_NAME));
	g_assert_null(lf_ui_daedra_window_get_open(ui));
	g_assert_false(lf_ui_daedra_window_attach(window, ui, &error));
	g_clear_error(&error);

	/* now the second one fits; a Daedra without its FLC still opens */
	g_assert_true(lf_ui_daedra_window_attach(second, ui, &error));
	g_assert_no_error(error);
	g_assert_null(lf_ui_daedra_window_get_video(second));
	g_assert_true(lf_ui_daedra_window_click(second));
	g_assert_null(lf_ui_daedra_window_get_open(ui));
	fx_clear(&fx);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/special/artifacts/catalogue", test_artifact_catalogue);
	g_test_add_func("/special/artifacts/create", test_artifact_create);
	g_test_add_func("/special/artifacts/oghma", test_artifact_oghma);
	g_test_add_func("/special/curses/clans-and-places", test_clans_and_places);
	g_test_add_func("/special/curses/vampire-infection", test_vampire_infection);
	g_test_add_func("/special/curses/lycanthrope-infection", test_lycanthrope_infection);
	g_test_add_func("/special/curses/vampire-rules", test_vampire_rules);
	g_test_add_func("/special/curses/lycanthrope-rules", test_lycanthrope_rules);
	g_test_add_func("/special/curses/racial-quests", test_racial_quests);
	g_test_add_func("/special/curses/state", test_curses_state);
	g_test_add_func("/special/save", test_special_save);
	g_test_add_func("/special/daedra/table", test_daedra_table);
	g_test_add_func("/special/daedra/select", test_daedra_select);
	g_test_add_func("/special/daedra/summon", test_daedra_summon);
	g_test_add_func("/special/daedra/state", test_daedra_state);
	g_test_add_func("/special/daedra/reputation-func", test_daedra_reputation_func);
	g_test_add_func("/special/window/offer", test_window_offer);
	g_test_add_func("/special/window/text", test_window_text);
	g_test_add_func("/special/window/frames", test_window_frames);
	return g_test_run();
}
