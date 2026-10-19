/*
 * lf-weapon-view.c - the first-person weapon (WEAPONxx.CIF)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U3.5 (combat).  Ports the drawing half of Daggerfall Unity's FPSWeapon
 * with WeaponBasics (animation table, file names) and ImageProcessing
 * (metal colour tables) (Copyright (C) 2009-2023 Daggerfall Workshop,
 * MIT License; see docs/licenses.org):
 *
 * - each LfWeaponState plays one CIF record (WeaponBasics row: record,
 *   frames, alignment, offset); the frame is the one LfMelee is on;
 * - frames are placed on the classic 320x200 view stretched to the
 *   window: scale (w / 320, h / 200), bottom aligned, left / centre /
 *   right by the row (FPSWeapon.AlignLeft/Center/Right);
 * - a left-hand weapon mirrors the idle, strike-down and strike-up
 *   records (the others are drawn for either hand) and swaps a right
 *   alignment for a left one;
 * - metals other than steel swap the palette indices 0x70..0x7F through
 *   the metal's colour table before the frame is converted to RGBA;
 * - an idle weapon bobs a few classic pixels while the player walks
 *   (controls.head-bobbing);
 * - CIF files decode on first use and frames upload on first draw;
 *   a missing file is one debug line, then nothing.
 *
 * The tables (animation rows, metal colours) are numbers of Daggerfall
 * Unity's source, not game data.
 */

#include "librefall.h"
#include "combat/lf-combat-private.h"
#include "combat/lf-casting-private.h"
#include "transmog/lf-transmog-private.h"

#include <math.h>
#include <string.h>

#define CLASSIC_WIDTH  (320.0f)
#define CLASSIC_HEIGHT (200.0f)

/* walking bob: cycles per second and amplitude in classic pixels */
#define BOB_FREQUENCY (1.6f)
#define BOB_AMPLITUDE_X (3.0f)
#define BOB_AMPLITUDE_Y (4.0f)
/* how fast the bob settles when the player stops (per second) */
#define BOB_SETTLE (6.0f)

/* M14 (U14.5): the glow's halo, classic pixels around the weapon */
#define GLOW_SPREAD (2.5f)

struct _LfWeaponView {
	GObject       parent_instance;

	LfConfig     *config;   /* owned */
	LfAssets     *assets;   /* owned */
	gboolean      visible;

	/* the melee state of the last update */
	gboolean      ready;
	LfWeaponType  type;
	LfWeaponState state;
	gint          frame;
	gboolean      left;
	gint          material;

	/* walking bob, classic pixels */
	gfloat        bob_phase;
	gfloat        bob_weight;

	GHashTable   *files;      /* CIF name -> LfCifRciFile */
	GHashTable   *textures;   /* "NAME/metal/record/frame" -> GrlTexture */
	GHashTable   *failed;     /* names and keys already reported */
	guint         generation; /* G7: the asset store's when the caches filled */

	/* M5 (U5.3): the player's cast animation plays (the weapon hides) */
	gboolean      casting;

	/* post-M7: screen pixels the weapon stands above a large HUD */
	gfloat        bottom_offset;

	/* M11 (U11.5): the off-hand weapon drawn idle (combat.both-hands),
	 * the weapon lowered while the casting hands are readied */
	gboolean      off_shown;
	LfWeaponType  off_type;
	gboolean      off_left;
	gint          off_material;
	gboolean      readied;
	/* M14 (U14.5): video.weapon-glow */
	LfSkill       glow_school;   /* LF_SKILL_NONE: no glow */
	gfloat        glow_rgb[3];
	gdouble       glow_time;     /* seconds, the pulse */
};

G_DEFINE_FINAL_TYPE(LfWeaponView, lf_weapon_view, G_TYPE_OBJECT)

/* ------------------------------------------------------------------ */
/* WeaponBasics tables                                                  */

#define ROW(r, n, a, o) { (r), (n), LF_WEAPON_ALIGN_##a, (o) }

/* MeleeWeaponAnims (hand-to-hand) */
static const LfWeaponAnim melee_anims[] = {
	ROW(0, 1, RIGHT, 0.15f), ROW(1, 5, CENTER, 0.0f), ROW(2, 5, CENTER, 0.0f),
	ROW(3, 5, CENTER, 0.0f), ROW(4, 5, CENTER, 0.0f), ROW(5, 5, CENTER, 0.0f),
	ROW(6, 5, CENTER, 0.0f)
};

/* GeneralWeaponAnims (blades, maces, flails, hammers, axes) */
static const LfWeaponAnim general_anims[] = {
	ROW(0, 1, RIGHT, 0.0f), ROW(1, 5, RIGHT, 0.0f), ROW(2, 5, RIGHT, 0.0f),
	ROW(3, 5, RIGHT, 0.0f), ROW(4, 5, LEFT, 0.0f), ROW(5, 5, LEFT, 0.0f),
	ROW(6, 5, RIGHT, 0.0f)
};

/* DaggerWeaponAnims */
static const LfWeaponAnim dagger_anims[] = {
	ROW(0, 1, RIGHT, 0.04f), ROW(1, 5, RIGHT, 0.0f), ROW(2, 5, RIGHT, 0.0f),
	ROW(3, 5, RIGHT, 0.0f), ROW(4, 5, LEFT, 0.0f), ROW(5, 5, LEFT, 0.0f),
	ROW(6, 5, RIGHT, 0.0f)
};

/* StaffWeaponAnims */
static const LfWeaponAnim staff_anims[] = {
	ROW(0, 1, RIGHT, 0.02f), ROW(1, 5, RIGHT, 0.0f), ROW(2, 5, RIGHT, 0.0f),
	ROW(3, 5, CENTER, 0.0f), ROW(4, 5, CENTER, 0.0f), ROW(5, 5, LEFT, 0.0f),
	ROW(6, 5, RIGHT, 0.0f)
};

/* MagicBattleAxeWeaponAnims (records 3, 4, 5 are stored rotated) */
static const LfWeaponAnim magic_battleaxe_anims[] = {
	ROW(0, 1, RIGHT, 0.0f), ROW(1, 5, RIGHT, 0.0f), ROW(2, 5, RIGHT, 0.0f),
	ROW(4, 5, RIGHT, 0.0f), ROW(5, 5, LEFT, 0.0f), ROW(3, 5, LEFT, 0.0f),
	ROW(6, 5, RIGHT, 0.0f)
};

/* BowWeaponAnims: one record */
static const LfWeaponAnim bow_anims[] = {
	ROW(0, 1, RIGHT, 0.0f), ROW(0, 7, RIGHT, 0.0f), ROW(0, 7, RIGHT, 0.0f),
	ROW(0, 7, RIGHT, 0.0f), ROW(0, 7, RIGHT, 0.0f), ROW(0, 7, RIGHT, 0.0f),
	ROW(0, 4, RIGHT, 0.0f)
};

/* WerecreatureWeaponAnims */
static const LfWeaponAnim werecreature_anims[] = {
	ROW(0, 1, CENTER, 0.02f), ROW(1, 5, RIGHT, 0.2f), ROW(2, 5, RIGHT, 0.0f),
	ROW(3, 5, RIGHT, 0.0f), ROW(4, 5, RIGHT, 0.0f), ROW(5, 5, LEFT, 0.0f),
	ROW(6, 5, LEFT, 0.2f)
};

#undef ROW

/* WeaponBasics.GetWeaponAnims */
const LfWeaponAnim *
lf_weapon_view_get_anim(
	LfWeaponType  weapon_type,
	LfWeaponState state
){
	const LfWeaponAnim *rows;

	switch (weapon_type) {
	case LF_WEAPON_TYPE_MELEE:
		rows = melee_anims;
		break;
	case LF_WEAPON_TYPE_DAGGER:
	case LF_WEAPON_TYPE_DAGGER_MAGIC:
		rows = dagger_anims;
		break;
	case LF_WEAPON_TYPE_STAFF:
	case LF_WEAPON_TYPE_STAFF_MAGIC:
		rows = staff_anims;
		break;
	case LF_WEAPON_TYPE_BATTLEAXE_MAGIC:
		rows = magic_battleaxe_anims;
		break;
	case LF_WEAPON_TYPE_BOW:
		rows = bow_anims;
		break;
	case LF_WEAPON_TYPE_WERECREATURE:
		rows = werecreature_anims;
		break;
	default:
		rows = general_anims;
		break;
	}
	if ((gint)state < (gint)LF_WEAPON_STATE_IDLE || (gint)state > (gint)LF_WEAPON_STATE_STRIKE_UP)
		state = LF_WEAPON_STATE_IDLE;
	return &rows[(gint)state];
}

/* ------------------------------------------------------------------ */
/* layout and metals                                                    */

gboolean
lf_weapon_view_is_flipped(
	LfWeaponState state,
	gboolean      mirrored
){
	return mirrored && (state == LF_WEAPON_STATE_IDLE ||
	                    state == LF_WEAPON_STATE_STRIKE_DOWN ||
	                    state == LF_WEAPON_STATE_STRIKE_UP);
}

void
lf_weapon_view_layout(
	const LfWeaponAnim *anim,
	LfWeaponState       state,
	gboolean            mirrored,
	gint                width,
	gint                height,
	gfloat              view_width,
	gfloat              view_height,
	gfloat             *out_rect
){
	gfloat scale_x;
	gfloat scale_y;
	gfloat w;
	gfloat h;
	LfWeaponAlign align;

	g_return_if_fail(anim != NULL);
	g_return_if_fail(out_rect != NULL);

	scale_x = view_width / CLASSIC_WIDTH;
	scale_y = view_height / CLASSIC_HEIGHT;
	w = (gfloat)width * scale_x;
	h = (gfloat)height * scale_y;

	/* a flipped right-aligned record aligns left (FPSWeapon.AlignRight) */
	align = anim->align;
	if (align == LF_WEAPON_ALIGN_RIGHT && lf_weapon_view_is_flipped(state, mirrored))
		align = LF_WEAPON_ALIGN_LEFT;

	switch (align) {
	case LF_WEAPON_ALIGN_LEFT:
		out_rect[0] = view_width * anim->offset;
		break;
	case LF_WEAPON_ALIGN_CENTER:
		out_rect[0] = view_width / 2.0f - w / 2.0f;
		break;
	case LF_WEAPON_ALIGN_RIGHT:
	default:
		out_rect[0] = view_width * (1.0f - anim->offset) - w;
		break;
	}
	out_rect[1] = view_height - h;
	out_rect[2] = w;
	out_rect[3] = h;
}

/* ImageProcessing.GetMetalColorTable, by DFU MetalTypes - 1 */
static const guint8 metal_tables[10][16] = {
	/* iron */
	{ 0x77, 0x78, 0x57, 0x79, 0x58, 0x59, 0x7A, 0x5A, 0x7B, 0x5B, 0x7C, 0x5C, 0x7D, 0x5D, 0x5E, 0x5F },
	/* steel: the files' own colours */
	{ 0x70, 0x71, 0x72, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7A, 0x7B, 0x7C, 0x7D, 0x7E, 0x7F },
	/* silver */
	{ 0xE0, 0x70, 0x50, 0x71, 0x51, 0x72, 0x73, 0x52, 0x74, 0x53, 0x75, 0x54, 0x55, 0x56, 0x57, 0x58 },
	/* elven */
	{ 0xE0, 0x70, 0x50, 0x71, 0x51, 0x72, 0x73, 0x52, 0x74, 0x53, 0x75, 0x54, 0x76, 0x56, 0x77, 0x78 },
	/* dwarven */
	{ 0x90, 0x91, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9A, 0x9B, 0x9C, 0x9D, 0x9E, 0x9F },
	/* mithril */
	{ 0x67, 0x68, 0x69, 0x6A, 0x6B, 0x6C, 0x6D, 0x6E, 0x6F, 0xD8, 0xD9, 0xDA, 0xDB, 0xDC, 0xDD, 0xDE },
	/* adamantium */
	{ 0x5A, 0x5B, 0x7C, 0x5C, 0x7D, 0x5D, 0x7E, 0x5E, 0x7F, 0xD8, 0xD9, 0xDA, 0xDB, 0xDC, 0xDD, 0xDE },
	/* ebony */
	{ 0x77, 0x78, 0x79, 0x7A, 0x7B, 0x7C, 0x7D, 0x7E, 0x7F, 0xD8, 0xD9, 0xDA, 0xDB, 0xDC, 0xDD, 0xDE },
	/* orcish */
	{ 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xCB, 0xCC, 0xCD, 0xCE, 0xCF, 0xD8, 0xD9, 0xDA, 0xDB, 0xDC, 0xDD },
	/* daedric */
	{ 0xEF, 0xF0, 0xF1, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF8, 0xF9, 0xFA, 0xFB, 0xFC, 0xFD, 0xFE }
};

/* material: DFU WeaponMaterialTypes (0 iron .. 9 daedric) */
const guint8 *
lf_weapon_view_metal_table(gint material)
{
	if (material < 0 || material > 9 || material == 1)
		return NULL;
	return metal_tables[material];
}

/* ImageProcessing.ChangeDye for DyeTargets.WeaponsAndArmor */
void
lf_weapon_view_apply_metal(
	guint8       *pixels,
	gsize         n,
	const guint8 *table
){
	gsize i;

	g_return_if_fail(pixels != NULL || n == 0);

	if (table == NULL)
		return;
	for (i = 0; i < n; i++) {
		if (pixels[i] >= 0x70 && pixels[i] <= 0x7F)
			pixels[i] = table[pixels[i] - 0x70];
	}
}

/* ------------------------------------------------------------------ */
/* GObject                                                              */

static void
lf_weapon_view_dispose(GObject *object)
{
	LfWeaponView *self;

	self = LF_WEAPON_VIEW(object);
	g_clear_pointer(&self->textures, g_hash_table_unref);
	g_clear_pointer(&self->files, g_hash_table_unref);
	g_clear_pointer(&self->failed, g_hash_table_unref);
	g_clear_object(&self->assets);
	g_clear_object(&self->config);
	G_OBJECT_CLASS(lf_weapon_view_parent_class)->dispose(object);
}

static void
lf_weapon_view_class_init(LfWeaponViewClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_weapon_view_dispose;
}

static void
lf_weapon_view_init(LfWeaponView *self)
{
	self->visible = TRUE;
	self->type = LF_WEAPON_TYPE_MELEE;
	self->state = LF_WEAPON_STATE_IDLE;
	self->material = -1;
	self->glow_school = LF_SKILL_NONE;
	self->files = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);
	self->textures = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);
	self->failed = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
}

/*
 * lf_weapon_view_get_cif_name:
 * Daggerfall Unity's WeaponBasics.GetWeaponFilename (MIT), implemented
 * by the contract because the mapping is a fixed fact of the data.
 */
const gchar *
lf_weapon_view_get_cif_name(LfWeaponType weapon_type)
{
	switch (weapon_type) {
	case LF_WEAPON_TYPE_LONG_BLADE:
		return "WEAPON04.CIF";
	case LF_WEAPON_TYPE_LONG_BLADE_MAGIC:
		return "WEAPO104.CIF";
	case LF_WEAPON_TYPE_STAFF:
		return "WEAPON01.CIF";
	case LF_WEAPON_TYPE_STAFF_MAGIC:
		return "WEAPO101.CIF";
	case LF_WEAPON_TYPE_DAGGER:
		return "WEAPON02.CIF";
	case LF_WEAPON_TYPE_DAGGER_MAGIC:
		return "WEAPO102.CIF";
	case LF_WEAPON_TYPE_MACE:
		return "WEAPON05.CIF";
	case LF_WEAPON_TYPE_MACE_MAGIC:
		return "WEAPO105.CIF";
	case LF_WEAPON_TYPE_FLAIL:
		return "WEAPON06.CIF";
	case LF_WEAPON_TYPE_FLAIL_MAGIC:
		return "WEAPO106.CIF";
	case LF_WEAPON_TYPE_WARHAMMER:
		return "WEAPON07.CIF";
	case LF_WEAPON_TYPE_WARHAMMER_MAGIC:
		return "WEAPO107.CIF";
	case LF_WEAPON_TYPE_BATTLEAXE:
		return "WEAPON08.CIF";
	case LF_WEAPON_TYPE_BATTLEAXE_MAGIC:
		return "WEAPO108.CIF";
	case LF_WEAPON_TYPE_BOW:
		return "WEAPON09.CIF";
	case LF_WEAPON_TYPE_MELEE:
		return "WEAPON10.CIF";
	case LF_WEAPON_TYPE_WERECREATURE:
		return "WEAPON11.CIF";
	case LF_WEAPON_TYPE_NONE:
	default:
		return NULL;
	}
}

LfWeaponView *
lf_weapon_view_new(
	LfConfig *config,
	LfAssets *assets
){
	LfWeaponView *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_ASSETS(assets), NULL);

	self = (LfWeaponView *)g_object_new(LF_TYPE_WEAPON_VIEW, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	self->assets = (LfAssets *)g_object_ref(assets);
	return self;
}

void
lf_weapon_view_set_visible(
	LfWeaponView *self,
	gboolean      visible
){
	g_return_if_fail(LF_IS_WEAPON_VIEW(self));

	self->visible = visible;
}

/*
 * lf_weapon_view_update:
 * Takes the melee state for the next draw and advances the walking
 * bob: it runs while an idle weapon walks and settles otherwise.
 */
void
lf_weapon_view_update(
	LfWeaponView *self,
	LfMelee      *melee,
	gfloat        delta,
	gboolean      moving
){
	gboolean bobbing;
	LfItem *weapon;

	g_return_if_fail(LF_IS_WEAPON_VIEW(self));
	g_return_if_fail(LF_IS_MELEE(melee));

	if (!isfinite(delta) || delta < 0.0f)
		delta = 0.0f;

	self->ready = lf_melee_is_ready(melee);
	self->type = lf_melee_get_weapon_type(melee);
	self->state = lf_melee_get_weapon_state(melee);
	self->frame = lf_melee_get_frame(melee);
	self->left = lf_melee_is_left_hand(melee);
	weapon = lf_melee_get_weapon(melee);
	/* M21 (U21.2): the tint follows the weapon's transmog look (the
	 * animation, as the stats, stay the weapon's own) */
	self->material = weapon != NULL ? lf_item_get_material(lf_transmog_visual_item(self->config, weapon)) : -1;
	/* gaps (G10): the collections window's preview of a weapon look tints the weapon in hand (the animation
	 * stays the weapon's own) */
	if (weapon != NULL) {
		LfItem *preview;

		preview = lf_transmog_preview_get(self->left ? LF_EQUIP_SLOT_LEFT_HAND : LF_EQUIP_SLOT_RIGHT_HAND);
		if (preview != NULL && lf_item_is_weapon(preview))
			self->material = lf_item_get_material(preview);
	}

	/* --- M5 (U5.3): hidden while the player's cast animation plays; the
	 * session's caster announced itself to the melee on its first cast --- */
	{
		GWeakRef *ref;
		GObject *cast;

		ref = (GWeakRef *)g_object_get_data(G_OBJECT(melee), LF_CASTING_MELEE_KEY);
		cast = ref != NULL ? g_weak_ref_get(ref) : NULL;
		self->casting = cast != NULL && lf_spell_cast_is_casting(LF_SPELL_CAST(cast));
		g_clear_object(&cast);
	}

	/* --- M11 (U11.5): the other hand's weapon when dual wielding --- */
	{
		gboolean both;
		LfItem *off;

		both = FALSE;
		g_object_get(self->config, "combat-both-hands", &both, NULL);
		off = both ? lf_melee_get_off_hand(melee, &self->off_left) : NULL;
		self->off_shown = off != NULL;
		self->off_type = off != NULL ? lf_item_get_weapon_type(off) : LF_WEAPON_TYPE_NONE;
		self->off_material = off != NULL ? lf_item_get_material(lf_transmog_visual_item(self->config, off)) : -1;
	}

	/* --- M14 (U14.5): the readied weapon's enchantment glows --- */
	{
		gboolean glow;

		glow = FALSE;
		g_object_get(self->config, "video-weapon-glow", &glow, NULL);
		self->glow_school = glow && weapon != NULL ?
		                    lf_weapon_glow_get_school(weapon, NULL) : LF_SKILL_NONE;
		if (!lf_weapon_glow_get_color(self->glow_school, self->glow_rgb))
			self->glow_school = LF_SKILL_NONE;
		self->glow_time += (gdouble)delta;
	}

	g_object_get(self->config, "controls-head-bobbing", &bobbing, NULL);
	/* M14 (U14.8): a11y.reduced-motion holds the weapon still */
	bobbing = bobbing && lf_a11y_get_motion_scale(self->config, LF_MOTION_EFFECT_WEAPON_SWAY) > 0.0;
	if (bobbing && moving && self->state == LF_WEAPON_STATE_IDLE) {
		self->bob_phase = fmodf(self->bob_phase + delta * BOB_FREQUENCY * 2.0f * (gfloat)G_PI,
		                        2.0f * (gfloat)G_PI);
		self->bob_weight = MIN(1.0f, self->bob_weight + delta * BOB_SETTLE);
	} else {
		self->bob_weight = MAX(0.0f, self->bob_weight - delta * BOB_SETTLE);
	}
}

/* ------------------------------------------------------------------ */
/* drawing                                                              */

/* reports a missing file or frame once */
static void
report_once(
	LfWeaponView *self,
	const gchar  *key,
	GError       *error
){
	if (g_hash_table_contains(self->failed, key))
		return;
	g_hash_table_add(self->failed, g_strdup(key));
	g_debug("first-person weapon %s: %s", key,
	        error != NULL ? error->message : "not available");
}

/* the CIF file, decoded once */
static LfCifRciFile *
get_file(
	LfWeaponView *self,
	const gchar  *name
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	LfCifRciFile *file;

	file = (LfCifRciFile *)g_hash_table_lookup(self->files, name);
	if (file != NULL || g_hash_table_contains(self->failed, name))
		return file;

	bytes = lf_vfs_map_arena2(lf_assets_get_vfs(self->assets), name, &error);
	if (bytes != NULL)
		file = lf_cif_rci_file_new_from_bytes(bytes, name, &error);
	if (file == NULL) {
		report_once(self, name, error);
		return NULL;
	}
	g_hash_table_insert(self->files, g_strdup(name), file);
	return file;
}

/* the uploaded texture of one frame, its metal applied */
static GrlTexture *
get_texture(
	LfWeaponView *self,
	LfCifRciFile *file,
	const gchar  *name,
	guint         record,
	guint         frame,
	gint          material
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfIndexedImage) indexed = NULL;
	g_autoptr(LfIndexedImage) tinted = NULL;
	g_autoptr(GBytes) rgba = NULL;
	g_autoptr(GrlImage) image = NULL;
	g_autofree gchar *key = NULL;
	const guint8 *table;
	GrlTexture *texture;
	LfPalette *palette;

	table = lf_weapon_view_metal_table(material);
	/* replacements tell every metal apart (steel has no palette swap) */
	key = g_strdup_printf("%s/%d/%u/%u", name, lf_dfu_metal_name(material) != NULL ? material : -1,
	                      record, frame);
	/* G7: the replacement packs changed (lf_assets_reload_textures()): decoded again */
	if (self->generation != lf_assets_get_generation(self->assets)) {
		self->generation = lf_assets_get_generation(self->assets);
		g_hash_table_remove_all(self->textures);
		g_hash_table_remove_all(self->failed);
	}
	texture = (GrlTexture *)g_hash_table_lookup(self->textures, key);
	if (texture != NULL || g_hash_table_contains(self->failed, key))
		return texture;

	/* a pack's frame (its own metal variant, as Daggerfall Unity) */
	image = lf_assets_load_cif_replacement(self->assets, name, record, frame, material);
	if (image != NULL)
		goto upload;

	indexed = lf_cif_rci_file_get_frame(file, record, frame, &error);
	palette = indexed != NULL ? lf_assets_get_palette(self->assets, &error) : NULL;
	if (indexed == NULL || palette == NULL) {
		report_once(self, key, error);
		return NULL;
	}

	/* the metal's palette swap on a copy of the indices */
	if (table != NULL) {
		g_autoptr(GBytes) swapped = NULL;
		guint8 *pixels;
		gsize n;

		pixels = (guint8 *)g_bytes_unref_to_data(
			g_bytes_ref(lf_indexed_image_get_pixels(indexed)), &n);
		lf_weapon_view_apply_metal(pixels, n, table);
		swapped = g_bytes_new_take(pixels, n);
		tinted = lf_indexed_image_new(lf_indexed_image_get_width(indexed),
		                              lf_indexed_image_get_height(indexed), swapped);
	}

	rgba = lf_indexed_image_to_rgba(tinted != NULL ? tinted : indexed, palette, 0);
	image = grl_image_new_from_pixels((gint)lf_indexed_image_get_width(indexed),
	                                  (gint)lf_indexed_image_get_height(indexed),
	                                  GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
	                                  (const guint8 *)g_bytes_get_data(rgba, NULL));
upload:
	texture = image != NULL ? grl_texture_new_from_image(image) : NULL;
	if (texture == NULL) {
		report_once(self, key, NULL);
		return NULL;
	}
	grl_texture_set_filter(texture, GRL_TEXTURE_FILTER_POINT);
	g_hash_table_insert(self->textures, g_steal_pointer(&key), texture);
	return texture;
}

void
lf_weapon_view_set_bottom_offset(
	LfWeaponView *self,
	gfloat        pixels
){
	g_return_if_fail(LF_IS_WEAPON_VIEW(self));

	self->bottom_offset = isfinite(pixels) && pixels > 0.0f ? pixels : 0.0f;
}

/*
 * draw_frame:
 * One weapon frame: the record of @state of @type's CIF at @frame, laid
 * out on the classic view, mirrored for the left hand, bobbing, above a
 * large HUD.  Returns FALSE when the file or frame is missing.
 */
static gboolean
draw_frame(
	LfWeaponView  *self,
	LfWeaponType   type,
	LfWeaponState  state,
	gint           frame,
	gboolean       left,
	gint           material,
	gboolean       glow,
	gint           width,
	gint           height
){
	const LfWeaponAnim *anim;
	const gchar *name;
	LfCifRciFile *file;
	GrlTexture *texture;
	GrlRectangle src;
	GrlRectangle dst;
	GrlVector2 origin;
	GrlColor white;
	gfloat rect[4];
	guint record_width;
	guint record_height;
	guint frames;
	gboolean flipped;

	name = lf_weapon_view_get_cif_name(type);
	if (name == NULL)
		return FALSE;
	file = get_file(self, name);
	if (file == NULL)
		return FALSE;

	/* the record of the state and the frame the melee is on */
	anim = lf_weapon_view_get_anim(type, state);
	frames = lf_cif_rci_file_get_frame_count(file, (guint)anim->record);
	if (frames == 0 || !lf_cif_rci_file_get_size(file, (guint)anim->record,
	                                              &record_width, &record_height)) {
		report_once(self, name, NULL);
		return FALSE;
	}
	frame = CLAMP(frame, 0, (gint)frames - 1);
	texture = get_texture(self, file, name, (guint)anim->record, (guint)frame, material);
	if (texture == NULL)
		return FALSE;

	/* the classic placement, bobbing, mirroring */
	lf_weapon_view_layout(anim, state, left, (gint)record_width, (gint)record_height,
	                      (gfloat)width, (gfloat)height, rect);
	if (self->bob_weight > 0.0f) {
		rect[0] += sinf(self->bob_phase) * BOB_AMPLITUDE_X * self->bob_weight *
		           (gfloat)width / CLASSIC_WIDTH;
		rect[1] += fabsf(cosf(self->bob_phase)) * BOB_AMPLITUDE_Y * self->bob_weight *
		           (gfloat)height / CLASSIC_HEIGHT;
	}
	flipped = lf_weapon_view_is_flipped(state, left);
	rect[1] -= self->bottom_offset;

	src.x = 0.0f;
	src.y = 0.0f;
	src.width = (gfloat)grl_texture_get_width(texture) * (flipped ? -1.0f : 1.0f);
	src.height = (gfloat)grl_texture_get_height(texture);
	dst.x = rect[0];
	dst.y = rect[1];
	dst.width = rect[2];
	dst.height = rect[3];
	origin.x = 0.0f;
	origin.y = 0.0f;
	white.r = 255;
	white.g = 255;
	white.b = 255;
	white.a = 255;
	grl_draw_texture_pro(texture, &src, &dst, &origin, 0.0f, &white);

	/* M14 (U14.5): an enchanted weapon's glow: the frame added eight
	 * times around itself and once over itself in the school's colour,
	 * pulsing */
	if (glow && self->glow_school != LF_SKILL_NONE) {
		static const gfloat dirs[9][2] = {
			{ 0.0f, 0.0f }, { 1.0f, 0.0f }, { -1.0f, 0.0f }, { 0.0f, 1.0f }, { 0.0f, -1.0f },
			{ 0.7f, 0.7f }, { -0.7f, 0.7f }, { 0.7f, -0.7f }, { -0.7f, -0.7f }
		};
		GrlColor glow;
		gfloat spread;
		gfloat alpha;
		guint i;

		alpha = lf_weapon_glow_pulse(self->glow_time);
		glow.r = (guint8)(self->glow_rgb[0] * 255.0f);
		glow.g = (guint8)(self->glow_rgb[1] * 255.0f);
		glow.b = (guint8)(self->glow_rgb[2] * 255.0f);
		glow.a = (guint8)(alpha * 0.5f * 255.0f);
		spread = GLOW_SPREAD * (gfloat)width / CLASSIC_WIDTH;
		grl_draw_begin_blend_mode(GRL_BLEND_ADDITIVE);
		for (i = 0; i < G_N_ELEMENTS(dirs); i++) {
			GrlRectangle halo;

			halo = dst;
			halo.x += dirs[i][0] * spread;
			halo.y += dirs[i][1] * spread;
			grl_draw_texture_pro(texture, &src, &halo, &origin, 0.0f, &glow);
		}
		grl_draw_end_blend_mode();
	}
	return TRUE;
}

void
lf_weapon_view_draw(
	LfWeaponView *self,
	gint          width,
	gint          height
){
	g_return_if_fail(LF_IS_WEAPON_VIEW(self));

	if (!self->visible || !self->ready || self->casting || self->readied || width <= 0 ||
	    height <= 0)
		return;
	/* M11 (U11.5): the off hand idle first, under the swinging one */
	if (self->off_shown)
		draw_frame(self, self->off_type, LF_WEAPON_STATE_IDLE, 0, self->off_left,
		           self->off_material, FALSE, width, height);
	/* M14 (U14.5): the glow is the readied (main hand) weapon's */
	draw_frame(self, self->type, self->state, self->frame, self->left, self->material, TRUE,
	           width, height);
}

/* M11 (U11.5): the casting hands are readied (the game sets it per frame) */
void
lf_weapon_view_set_readied(
	LfWeaponView *self,
	gboolean      readied
){
	g_return_if_fail(LF_IS_WEAPON_VIEW(self));

	self->readied = readied;
}

gboolean
lf_weapon_view_is_off_hand_shown(LfWeaponView *self)
{
	g_return_val_if_fail(LF_IS_WEAPON_VIEW(self), FALSE);

	return self->off_shown;
}

/* M14 (U14.5) */
LfSkill
lf_weapon_view_get_glow(
	LfWeaponView *self,
	gfloat       *rgb
){
	g_return_val_if_fail(LF_IS_WEAPON_VIEW(self), LF_SKILL_NONE);

	if (rgb != NULL) {
		rgb[0] = self->glow_school != LF_SKILL_NONE ? self->glow_rgb[0] : 0.0f;
		rgb[1] = self->glow_school != LF_SKILL_NONE ? self->glow_rgb[1] : 0.0f;
		rgb[2] = self->glow_school != LF_SKILL_NONE ? self->glow_rgb[2] : 0.0f;
	}
	return self->glow_school;
}

void
lf_weapon_view_release_gpu(LfWeaponView *self)
{
	g_return_if_fail(LF_IS_WEAPON_VIEW(self));
	g_hash_table_remove_all(self->textures);
}
