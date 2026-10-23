/*
 * lf-test-packs.c - synthetic asset packs: animal frames and an enemy pack
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * See lf-test-packs.h.  The CSV files use the column names the enemy
 * packs ship (the format docs/entity/enemy-expansion.org describes);
 * every row is invented.
 */

#include "lf-test-packs.h"
#include "lf-test-dfmod.h"

#include <libregnum.h>
#include <glib/gstdio.h>
#include <string.h>

static const gchar monsters_csv[] =
	"ID,Name,Career,Level,Behaviour,Affinity,Team,Group,Language,MaleTexture,FemaleTexture,"
	"CorpseTextureArchive,CorpseTextureRecord,HasIdle,CastsMagic,NoSpellAnims,HasRangedAttack,"
	"PrimaryAttackAnimFrames,PrimaryAttackAnimFrames2,ChanceForAttack2,PrimaryAttackAnimFrames3,"
	"ChanceForAttack3,MinDamage,MaxDamage,MinHealth,MaxHealth,ArmorValue,Weight,CanOpenDoors,"
	"LootTableKey,MoveSound,BarkSound,AttackSound,ParrySounds,SeesThroughInvisibility,"
	"MinMetalToHit,Spellbook,OnHit,NoShadow,GlowColor,NoBlood\n"
	"256,Test Goblin,Goblin,2,General,Darkness,Orcs,Humanoid,Orcish,1600,1600,1600,20,TRUE,,,,"
	"\"{0,1,-1,2}\",\"{2,1,-1,0}\",40,,,3,7,11,20,2,200,TRUE,A,204,314,138,TRUE,,Silver,,1,,,\n"
	"257,Test Wisp,Wisp,9,Spectral,Daylight,Nymphs,,Spriggan,1602,1602,254,47,TRUE,,,,"
	"\"{0,-1,1}\",,,,,1,10,17,66,4,0,,,65,13,65,,,,,13,TRUE,\"{1.8, 8.8, 8.8, 0.1}\",\n"
	"258,Test Shade,Goblin,3,General,Skeletal,Undead,Undead,,1600,1600,1600,20,TRUE,,,,"
	"\"{0,1,-1,2}\",,,,,2,4,30,40,4,100,,,204,314,138,,,,,3,TRUE,,TRUE\n"
	"259,Test Hexer,Goblin,4,General,Darkness,Magic,Elementals,Klingon,1600,1600,1600,20,TRUE,TRUE,"
	"TRUE,,\"{0,1,-1,2}\",,,,,1,3,20,30,2,100,,,204,314,138,,,,\"500, FireDaedra, Bogus\",10,"
	",,\n"
	"260,Test Regrower,Goblin,5,General,Darkness,Orcs,Humanoid,Orcish,1600,1600,1600,19,TRUE,,,,"
	"\"{0,1,-1,2}\",\"{1,-1,0}\",,\"{2,-1,1}\",,2,5,40,50,3,300,,,204,314,138,,,,,77,,,\n"
	"oops,Not A Row\n";

static const gchar classes_csv[] =
	"ID,Name,Career,Behaviour,Affinity,Team,Language,MaleTexture,FemaleTexture,"
	"CorpseTextureArchive,CorpseTextureRecord,FemaleCorpseTextureArchive,"
	"FemaleCorpseTextureRecord,HasIdle,CastsMagic,HasRangedAttack,PrimaryAttackAnimFrames,"
	"PrimaryAttackAnimFrames2,ChanceForAttack2,PrimaryAttackAnimFrames3,ChanceForAttack3,"
	"CanOpenDoors,EquipmentTable,LootTableKey,ParrySounds,SeesThroughInvisibility,"
	"MinMetalToHit,Spellbook,OnHit,ForcedGender\n"
	"384,Test Druid,Druid,General,Human,Bears,Streetwise,1509,1509,1509,25,,,TRUE,TRUE,,"
	"\"{ 0, 1, -1, 2 }\",,,,,TRUE,Mage,U,,,,Class,,Female\n"
	"387,Test Rider,Druid,General,Human,Criminals,Streetwise,1600,1600,1600,20,,,TRUE,,,"
	"\"{0,1,-1,2}\",,,,,,Rogue,O,,,,,,\n"
	"388,Test Sentry,Druid,General,Human,CityWatch,Etiquette,1600,1600,1600,20,,,TRUE,,,"
	"\"{0,1,-1,2}\",,,,,,Guard,,,,,,,Male\n";

static const gchar careers_csv[] =
	"Name,HitPointsPerLevel,Strength,Intelligence,Willpower,Agility,Endurance,Personality,"
	"Speed,Luck,Magic,Fire,Frost,Shock,Poison,Paralysis,HumanoidAttackModifier\n"
	"Goblin,4,77,20,30,40,30,30,30,50,,Immune,,,,,\n"
	"Druid,6,50,55,60,40,60,40,40,55,,,,,Resistant,,\n";

static const gchar monster_changes_csv[] =
	"ID,Level,MinDamage,MaxDamage,MinDamage2,MaxDamage2,MinDamage3,MaxDamage3,ArmorValue,"
	"MinHealth,MaxHealth,Team,MaleTexture,FemaleTexture\n"
	"0,,,,,,,,,,99,Nymphs,,\n";

static const gchar encounters_csv[] =
	"Name,Table Indices,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20\n"
	"DefaultCrypt,0,256,256,257,384,256,256,256,256,256,256,256,256,256,256,256,256,256,256,"
	"256,256\n"
	"TestCave,6,258,258,258,258,258,258,258,258,258,258,258,258,258,258,258,258,258,258,258,258\n"
	"TestTwin,\"{19; 6}\",259,259,259,259,259,259,259,259,259,259,259,259,259,259,259,259,259,259,"
	"259,259\n"
	"TestDune,\"{21; 20}\",260,260,260,260,260,260,260,260,260,260,260,260,260,260,260,260,260,260,260,260\n"
	"TestMoved,7,256,256,256,256,256,256,256,256,256,256,256,256,256,256,256,256,256,256,256,256\n"
	"TestShort,8,256,256\n"
	"TestMoved,8,384,384,384,384,384,384,384,384,384,384,384,384,384,384,384,384,384,384,384,384\n";

/* SpellRecords.json: the spiders' paralysis 66 (no SPELLS.STD in the
 * synthetic world), two castable records past it, one whose only effect
 * is unknown (kept, cannot be cast), an entry that is no object and one
 * without an index (both skipped) */
static const gchar spells_json[] =
	"[\n"
	"  { \"index\": 66, \"spellName\": \"Test Spider Touch\", \"element\": 4, \"rangeType\": 1, "
	"\"effects\": [ { \"type\": 0, \"subType\": -1, \"durationBase\": 2, \"durationMod\": 1, "
	"\"durationPerLevel\": 1, \"chanceBase\": 100, \"chanceMod\": 1, \"chancePerLevel\": 1 } ] },\n"
	"  { \"index\": 500, \"spellName\": \"!Test Leech\", \"element\": 4, \"rangeType\": 1, "
	"\"icon\": 8, \"effects\": [ { \"type\": 11, \"subType\": 8, \"magnitudeBaseLow\": 4, "
	"\"magnitudeBaseHigh\": 4, \"magnitudeLevelBase\": 1, \"magnitudeLevelHigh\": 4, "
	"\"magnitudePerLevel\": 1 } ] },\n"
	"  { \"index\": 501, \"spellName\": \"!Test Odd\", \"element\": 4, \"rangeType\": 1, "
	"\"effects\": [ { \"type\": 99, \"subType\": 3 }, { \"type\": 4, \"subType\": 0, "
	"\"magnitudeBaseLow\": 1, \"magnitudeBaseHigh\": 2, \"magnitudeLevelBase\": 1, "
	"\"magnitudeLevelHigh\": 1, \"magnitudePerLevel\": 1 } ] },\n"
	"  { \"index\": 502, \"spellName\": \"!Test Nothing\", \"element\": 4, \"rangeType\": 1, "
	"\"effects\": [ { \"type\": 98 } ] },\n"
	"  \"not a record\",\n"
	"  { \"spellName\": \"no index\" }\n"
	"]\n";

/* modsettings.json in Daggerfall Unity's layout; %s is the toggle's value */
static const gchar settings_json[] =
	"{ \"Version\": null, \"Sections\": [ { \"Name\": \"Cheat\", \"Keys\": [ "
	"{ \"Value\": %s, \"Name\": \"DisableTrollRespawn\", \"Description\": \"test\" } ] } ] }\n";

/* the corpse prefab of the regrower (archive 1600 record 19) */
static const gchar prefab_json[] =
	"{ \"Components\": [ { \"Archive\": 1600, \"Record\": 19, \"AshArchive\": 1600, "
	"\"AshRecord\": 18, \"RespawnTime\": 2.0, \"$type\": \"Test.CorpseBillboard\" }, "
	"{ \"$type\": \"Test.Serializer\" } ], \"Children\": null }\n";

static const gchar sidecar_xml[] =
	"<?xml version=\"1.0\"?>\n<info>\n\t<scaleX>0.5</scaleX>\n\t<scaleY>0.5</scaleY>\n</info>\n";

static const gchar manifest_json[] =
	"{ \"ModTitle\": \"Test Enemies\", \"ModVersion\": \"1.0\", "
	"\"ModAuthor\": \"librefall tests\", \"ContactInfo\": \"\", "
	"\"DFUnity_Version\": \"1.0\", \"ModDescription\": \"Synthetic enemies\", "
	"\"GUID\": \"00000000-1111-2222-3333-555555555555\", \"Dependencies\": [] }";

/* the frames of record @r of a 21- or 26-record archive */
static guint
record_frames(
	guint    r,
	gboolean spells
){
	if (r < 5)
		return 4;
	if (r < 10)
		return 3;
	if (r < 15)
		return 1;
	if (r < 20)
		return 2;
	if (spells && r < 25)
		return 4;
	return 1;
}

/* solid RGBA pixels */
static GBytes *
solid(
	guint  width,
	guint  height,
	guint8 shade
){
	guint8 *pixels;
	gsize n;
	gsize i;

	n = (gsize)width * height;
	pixels = (guint8 *)g_malloc(n * 4);
	for (i = 0; i < n; i++) {
		pixels[i * 4 + 0] = shade;
		pixels[i * 4 + 1] = (guint8)(255 - shade);
		pixels[i * 4 + 2] = 40;
		pixels[i * 4 + 3] = 255;
	}
	return g_bytes_new_take(pixels, n * 4);
}

/* the asset list under construction: names and data kept alive */
typedef struct {
	GArray    *assets;   /* LfTestDfmodAsset */
	GPtrArray *strings;  /* gchar*, owned */
	GPtrArray *bytes;    /* GBytes*, owned */
} Builder;

static void
builder_init(Builder *b)
{
	b->assets = g_array_new(FALSE, TRUE, sizeof(LfTestDfmodAsset));
	b->strings = g_ptr_array_new_with_free_func(g_free);
	b->bytes = g_ptr_array_new_with_free_func((GDestroyNotify)g_bytes_unref);
}

static GBytes *
builder_finish(Builder *b)
{
	GBytes *out;

	out = lf_test_dfmod_build(NULL, (const LfTestDfmodAsset *)(gpointer)b->assets->data,
	                          b->assets->len);
	g_array_unref(b->assets);
	g_ptr_array_unref(b->strings);
	g_ptr_array_unref(b->bytes);
	return out;
}

static const gchar *
keep(
	Builder *b,
	gchar   *s
){
	g_ptr_array_add(b->strings, s);
	return s;
}

static void
add_text(
	Builder     *b,
	const gchar *name,
	const gchar *container,
	const gchar *text
){
	LfTestDfmodAsset a;
	GBytes *data;

	data = g_bytes_new_static(text, strlen(text));
	g_ptr_array_add(b->bytes, data);
	memset(&a, 0, sizeof(a));
	a.kind = LF_TEST_DFMOD_TEXT;
	a.name = name;
	a.container = container;
	a.data = data;
	g_array_append_val(b->assets, a);
}

static void
add_texture(
	Builder     *b,
	const gchar *folder,
	guint        archive,
	guint        record,
	guint        frame,
	guint        width,
	guint        height,
	guint8       shade
){
	LfTestDfmodAsset a;
	GBytes *data;

	data = solid(width, height, shade);
	g_ptr_array_add(b->bytes, data);
	memset(&a, 0, sizeof(a));
	a.kind = LF_TEST_DFMOD_TEXTURE;
	a.name = keep(b, g_strdup_printf("%u_%u-%u", archive, record, frame));
	a.container = keep(b, g_strdup_printf("assets/textures/%s/%u_%u-%u.png", folder, archive, record,
	                                      frame));
	a.format = 4;
	a.width = width;
	a.height = height;
	a.data = data;
	g_array_append_val(b->assets, a);
}

/* every frame of a synthetic sprite archive */
static void
add_archive(
	Builder     *b,
	const gchar *folder,
	guint        archive,
	gboolean     spells
){
	guint records;
	guint r;

	records = spells ? 26 : 21;
	for (r = 0; r < records; r++) {
		guint f;

		for (f = 0; f < record_frames(r, spells); f++)
			add_texture(b, folder, archive, r, f, 8 + r, 16, (guint8)(r * 9 + f));
	}
}

GBytes *
lf_test_packs_enemy_bundle(void)
{
	Builder b;

	builder_init(&b);
	add_text(&b, "testenemies.dfmod", "assets/game/mods/testenemies/testenemies.dfmod.json",
	         manifest_json);
	add_text(&b, "MonsterBase.mdb", "assets/game/mods/testenemies/text/MonsterBase.mdb.csv",
	         monsters_csv);
	add_text(&b, "ClassBase.mdb", "assets/game/mods/testenemies/text/ClassBase.mdb.csv", classes_csv);
	add_text(&b, "CareerBase.cdb", "assets/game/mods/testenemies/text/CareerBase.cdb.csv", careers_csv);
	add_text(&b, "ClassicMonsterReplacement.mdb",
	         "assets/game/mods/testenemies/text/ClassicMonsterReplacement.mdb.csv", monster_changes_csv);
	add_text(&b, "DefaultTableReplacement.tdb",
	         "assets/game/mods/testenemies/text/DefaultTableReplacement.tdb.csv", encounters_csv);
	add_text(&b, "1600_0-0", "assets/game/mods/testenemies/textures/test - goblin/1600_0-0.xml",
	         sidecar_xml);
	add_text(&b, "SpellRecords", "assets/game/mods/testenemies/SpellRecords.json", spells_json);
	add_text(&b, "modsettings", "assets/game/mods/testenemies/modsettings.json",
	         keep(&b, g_strdup_printf(settings_json, "false")));
	add_text(&b, "1600_19.imported", "assets/game/mods/testenemies/1600_19.imported.json", prefab_json);
	add_archive(&b, "test - goblin", LF_TEST_PACKS_MONSTER_TEX, FALSE);
	add_archive(&b, "test - druid", LF_TEST_PACKS_CLASS_TEX, TRUE);
	return builder_finish(&b);
}

void
lf_test_packs_write_png(
	const gchar *dir,
	const gchar *relative,
	guint        width,
	guint        height
){
	g_autoptr(GrlImage) image = NULL;
	g_autofree gchar *file = NULL;
	g_autofree gchar *parent = NULL;
	GrlColor color;

	file = g_build_filename(dir, relative, NULL);
	parent = g_path_get_dirname(file);
	g_assert_cmpint(g_mkdir_with_parents(parent, 0700), ==, 0);
	color.r = 200;
	color.g = 120;
	color.b = 40;
	color.a = 255;
	image = grl_image_new_color((gint)width, (gint)height, &color);
	g_assert_true(grl_image_export(image, file));
}

/* @dir/@relative holding @text */
static void
write_text(
	const gchar *dir,
	const gchar *relative,
	const gchar *text
){
	g_autofree gchar *file = NULL;
	g_autofree gchar *parent = NULL;

	file = g_build_filename(dir, relative, NULL);
	parent = g_path_get_dirname(file);
	g_assert_cmpint(g_mkdir_with_parents(parent, 0700), ==, 0);
	g_assert_true(g_file_set_contents(file, text, -1, NULL));
}

/* a sprite archive loose under @dir/Textures */
static void
write_archive(
	const gchar *dir,
	guint        archive,
	gboolean     spells
){
	guint records;
	guint r;

	records = spells ? 26 : 21;
	for (r = 0; r < records; r++) {
		guint f;

		for (f = 0; f < record_frames(r, spells); f++) {
			g_autofree gchar *relative = NULL;

			relative = g_strdup_printf("Textures/%u_%u-%u.png", archive, r, f);
			lf_test_packs_write_png(dir, relative, 8 + r, 16);
		}
	}
}

void
lf_test_packs_enemy_write_loose(const gchar *dir)
{
	write_text(dir, "Text/MonsterBase.mdb.csv", monsters_csv);
	write_text(dir, "Text/ClassBase.mdb.csv", classes_csv);
	write_text(dir, "Text/CareerBase.cdb.csv", careers_csv);
	write_text(dir, "Text/ClassicMonsterReplacement.mdb.csv", monster_changes_csv);
	write_text(dir, "Text/DefaultTableReplacement.tdb.csv", encounters_csv);
	write_text(dir, "Textures/1600_0-0.xml", sidecar_xml);
	write_text(dir, "SpellRecords.json", spells_json);
	lf_test_packs_enemy_write_settings(dir, FALSE);
	write_text(dir, "1600_19.imported.json", prefab_json);
	write_archive(dir, LF_TEST_PACKS_MONSTER_TEX, FALSE);
	write_archive(dir, LF_TEST_PACKS_CLASS_TEX, TRUE);
}

void
lf_test_packs_enemy_write_emission(const gchar *dir)
{
	g_autoptr(GrlImage) image = NULL;
	g_autofree gchar *file = NULL;
	g_autofree gchar *parent = NULL;
	guint8 pixels[8 * 16 * 4];
	guint y;
	guint x;

	for (y = 0; y < 16; y++) {
		for (x = 0; x < 8; x++) {
			guint8 *p;

			p = &pixels[(y * 8 + x) * 4];
			p[0] = y < 4 ? 90 : y < 8 ? 0 : 200;
			p[1] = y < 4 ? 90 : y < 8 ? 0 : 100;
			p[2] = y < 4 ? 90 : y < 8 ? 0 : 50;
			p[3] = y < 4 ? 0 : 255;
		}
	}
	file = g_build_filename(dir, "Textures", "1600_0-0_Emission.png", NULL);
	parent = g_path_get_dirname(file);
	g_assert_cmpint(g_mkdir_with_parents(parent, 0700), ==, 0);
	image = grl_image_new_from_pixels(8, 16, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, pixels);
	g_assert_true(grl_image_export(image, file));
}

void
lf_test_packs_enemy_write_settings(
	const gchar *dir,
	gboolean     respawn_off
){
	g_autofree gchar *text = NULL;

	text = g_strdup_printf(settings_json, respawn_off ? "true" : "false");
	write_text(dir, "modsettings.json", text);
}

void
lf_test_packs_enemy_write_text(
	const gchar *dir,
	const gchar *relative,
	const gchar *text
){
	write_text(dir, relative, text);
}

GBytes *
lf_test_packs_animal_bundle(
	guint  record,
	guint  frames,
	guint8 shade
){
	static const gchar animals_json[] =
		"{ \"ModTitle\": \"Test Animals\", \"ModVersion\": \"1.0\", "
		"\"ModAuthor\": \"librefall tests\", \"ContactInfo\": \"\", "
		"\"DFUnity_Version\": \"1.0\", \"ModDescription\": \"Synthetic frames\", "
		"\"GUID\": \"00000000-1111-2222-3333-666666666666\", \"Dependencies\": [] }";
	Builder b;
	guint f;

	builder_init(&b);
	add_text(&b, "testanimals.dfmod", "assets/game/mods/testanimals/testanimals.dfmod.json",
	         animals_json);
	for (f = 0; f < frames; f++)
		add_texture(&b, "animals", 201, record, f, 2, 2, shade);
	return builder_finish(&b);
}

void
lf_test_packs_install_manifest(
	const gchar *assets,
	const gchar *id
){
	g_autofree gchar *text = NULL;
	g_autofree gchar *relative = NULL;

	text = g_strdup_printf("id: \"%s\"\nnexus-mod: 1\nfile-id: 1\nfile-name: \"%s.zip\"\n"
	                       "version: \"1.0\"\ninstalled: 1\ninstalled-at: \"2026-01-01T00:00:00Z\"\n",
	                       id, id);
	relative = g_build_filename(id, "librefall-asset.yaml", NULL);
	write_text(assets, relative, text);
}
