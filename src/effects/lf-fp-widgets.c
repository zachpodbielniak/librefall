/*
 * lf-fp-widgets.c - first-person shield, handheld torch, weapon condition
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 (U14.5).  Behaviour re-derived from the descriptions of DFO's
 * shield and weapon widgets and of DFU's handheld torch mods (their code
 * is permission-only and not used): which hand holds what, when it
 * shows, how it moves.  Every shape is drawn here from triangles,
 * circles and lines in the classic 320x200 view stretched to the window,
 * like the weapon view; nothing is read from or shipped as art.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

#define CLASSIC_WIDTH  (320.0f)
#define CLASSIC_HEIGHT (200.0f)

/* walking bob, as the weapon view's (classic pixels, cycles a second) */
#define BOB_FREQUENCY   (1.6f)
#define BOB_AMPLITUDE_X (3.0f)
#define BOB_AMPLITUDE_Y (4.0f)
#define BOB_SETTLE      (6.0f)

/* the shield at rest and in its guard, classic pixels (left side) */
#define SHIELD_REST_X  (60.0f)
#define SHIELD_REST_Y  (198.0f)
#define SHIELD_GUARD_X (96.0f)
#define SHIELD_GUARD_Y (178.0f)

/* the light's hand, classic pixels (left side) */
#define LIGHT_X (66.0f)
#define LIGHT_Y (200.0f)

/* the session data key of lf_fp_widgets_get_for_session() */
#define SESSION_KEY "lf-fp-widgets"

/* the armour group indices of the shields (DFU Armor) */
#define ARMOR_BUCKLER (7)
#define ARMOR_ROUND   (8)
#define ARMOR_KITE    (9)
#define ARMOR_TOWER   (10)

struct _LfFpWidgets {
	GObject          parent_instance;

	LfConfig        *config;      /* owned */
	gboolean         visible;

	LfFpShieldShape  shield;
	gfloat           shield_rgb[3];
	gfloat           guard;       /* 0 .. 1 */
	LfFpLightKind    light;
	gboolean         off_left;
	gfloat           weapon_condition;   /* -1: none */
	gfloat           shield_condition;   /* -1: none */
	gboolean         bars_placed;        /* the HUD layout's place for the bars */
	gfloat           bars_at[3];         /* x, y, scale (0: hidden) */

	gdouble          time;        /* flame and pulse clock, seconds */
	gfloat           bob_phase;
	gfloat           bob_weight;
};

G_DEFINE_FINAL_TYPE(LfFpWidgets, lf_fp_widgets, G_TYPE_OBJECT)

/* ------------------------------------------------------------------ */
/* classification                                                       */

LfFpShieldShape
lf_fp_widgets_shield_shape_for_item(LfItem *item)
{
	if (item == NULL || !LF_IS_ITEM(item) || !lf_item_is_shield(item))
		return LF_FP_SHIELD_SHAPE_NONE;
	switch (lf_item_get_group_index(item)) {
	case ARMOR_BUCKLER:
		return LF_FP_SHIELD_SHAPE_BUCKLER;
	case ARMOR_KITE:
		return LF_FP_SHIELD_SHAPE_KITE;
	case ARMOR_TOWER:
		return LF_FP_SHIELD_SHAPE_TOWER;
	case ARMOR_ROUND:
	default:
		return LF_FP_SHIELD_SHAPE_ROUND;
	}
}

/* the lighting table's light items (lf-lighting.c's light_item_reach()) */
static gboolean
is_light_template(gint template_index)
{
	guint n;

	for (n = 0; ; n++) {
		g_autofree gchar *path = NULL;
		gint64 value;

		path = g_strdup_printf("light-items/%u/0", n);
		if (!lf_tables_lookup_int(lf_tables_get_default(), "lighting", path, &value))
			return FALSE;
		if (value == (gint64)template_index)
			return TRUE;
	}
}

LfFpLightKind
lf_fp_widgets_light_kind_for_item(LfItem *item)
{
	gint template_index;

	if (item == NULL || !LF_IS_ITEM(item) || lf_item_get_condition(item) <= 0)
		return LF_FP_LIGHT_KIND_NONE;
	template_index = lf_item_get_template_index(item);
	if (!is_light_template(template_index))
		return LF_FP_LIGHT_KIND_NONE;
	switch (template_index) {
	case LF_FP_WIDGETS_LANTERN_TEMPLATE:
		return LF_FP_LIGHT_KIND_LANTERN;
	case LF_FP_WIDGETS_CANDLE_TEMPLATE:
		return LF_FP_LIGHT_KIND_CANDLE;
	case LF_FP_WIDGETS_TORCH_TEMPLATE:
	default:
		return LF_FP_LIGHT_KIND_TORCH;
	}
}

void
lf_fp_widgets_material_color(
	gint    material,
	gfloat *rgb
){
	/* plate: iron .. daedric */
	static const gfloat plate[10][3] = {
		{ 0.42f, 0.40f, 0.38f },   /* iron */
		{ 0.66f, 0.68f, 0.70f },   /* steel */
		{ 0.82f, 0.84f, 0.88f },   /* silver */
		{ 0.80f, 0.70f, 0.38f },   /* elven */
		{ 0.70f, 0.48f, 0.24f },   /* dwarven */
		{ 0.62f, 0.74f, 0.86f },   /* mithril */
		{ 0.30f, 0.34f, 0.36f },   /* adamantium */
		{ 0.16f, 0.15f, 0.18f },   /* ebony */
		{ 0.38f, 0.48f, 0.26f },   /* orcish */
		{ 0.52f, 0.12f, 0.10f }    /* daedric */
	};
	gint index;

	g_return_if_fail(rgb != NULL);

	if (material >= 0x200 && material <= 0x209) {
		index = material - 0x200;
		rgb[0] = plate[index][0];
		rgb[1] = plate[index][1];
		rgb[2] = plate[index][2];
	} else if (material >= 0x100 && material < 0x200) {
		/* chain */
		rgb[0] = 0.55f;
		rgb[1] = 0.56f;
		rgb[2] = 0.58f;
	} else {
		/* leather and wood */
		rgb[0] = 0.45f;
		rgb[1] = 0.30f;
		rgb[2] = 0.16f;
	}
}

gfloat
lf_fp_widgets_flicker(gdouble time)
{
	gdouble f;

	if (!isfinite(time))
		time = 0.0;
	/* three unrelated sines: a flame that never repeats visibly */
	f = 1.0 + 0.08 * sin(time * 11.3) + 0.05 * sin(time * 23.7 + 1.3) +
	    0.035 * sin(time * 5.1 + 0.4);
	return (gfloat)CLAMP(f, 0.8, 1.15);
}

void
lf_fp_widgets_condition_color(
	gfloat  fraction,
	gfloat *rgb
){
	g_return_if_fail(rgb != NULL);

	if (!isfinite(fraction))
		fraction = 0.0f;
	fraction = CLAMP(fraction, 0.0f, 1.0f);
	if (fraction >= 0.5f) {
		rgb[0] = 1.0f - (fraction - 0.5f) * 2.0f * 0.7f;
		rgb[1] = 0.85f;
		rgb[2] = 0.2f;
	} else {
		rgb[0] = 1.0f;
		rgb[1] = 0.85f * fraction * 2.0f;
		rgb[2] = 0.15f;
	}
}

/* ------------------------------------------------------------------ */
/* state                                                                */

LfFpWidgets *
lf_fp_widgets_new(LfConfig *config)
{
	LfFpWidgets *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);

	self = (LfFpWidgets *)g_object_new(LF_TYPE_FP_WIDGETS, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	return self;
}

static gfloat
condition_of(LfItem *item)
{
	gint max;

	max = lf_item_get_max_condition(item);
	if (max <= 0)
		return 1.0f;
	return CLAMP((gfloat)lf_item_get_condition(item) / (gfloat)max, 0.0f, 1.0f);
}

/* the first carried light source with condition left */
static LfFpLightKind
carried_light(LfEntity *holder)
{
	LfItemCollection *items;
	guint count;
	guint i;

	items = lf_entity_get_items(holder);
	if (items == NULL)
		return LF_FP_LIGHT_KIND_NONE;
	count = lf_item_collection_get_count(items);
	for (i = 0; i < count; i++) {
		LfFpLightKind kind;

		kind = lf_fp_widgets_light_kind_for_item(lf_item_collection_get_item(items, i));
		if (kind != LF_FP_LIGHT_KIND_NONE)
			return kind;
	}
	return LF_FP_LIGHT_KIND_NONE;
}

/*
 * lf_fp_widgets_update_state:
 * The off hand is the side the weapon is not on.  A shield always
 * occupies it (shown or not); the light needs it free and the weapon
 * one-handed.
 */
void
lf_fp_widgets_update_state(
	LfFpWidgets *self,
	LfEntity    *holder,
	LfItem      *weapon,
	gboolean     left_hand,
	gboolean     swinging,
	gfloat       dt,
	gboolean     moving
){
	LfEquipTable *equipment;
	LfItem *off;
	LfFpShieldShape shape;
	gboolean shield_widget;
	gboolean weapon_widget;
	gboolean torch;
	gboolean bobbing;

	g_return_if_fail(LF_IS_FP_WIDGETS(self));
	g_return_if_fail(holder == NULL || LF_IS_ENTITY(holder));
	g_return_if_fail(weapon == NULL || LF_IS_ITEM(weapon));

	if (!isfinite(dt) || dt < 0.0f)
		dt = 0.0f;
	shield_widget = FALSE;
	weapon_widget = FALSE;
	torch = FALSE;
	bobbing = FALSE;
	g_object_get(self->config, "ui-shield-widget", &shield_widget, "ui-weapon-widget",
	             &weapon_widget, "video-handheld-torch", &torch,
	             "controls-head-bobbing", &bobbing, NULL);

	self->time += (gdouble)dt;
	self->off_left = !left_hand;
	self->shield = LF_FP_SHIELD_SHAPE_NONE;
	self->light = LF_FP_LIGHT_KIND_NONE;
	self->weapon_condition = -1.0f;
	self->shield_condition = -1.0f;
	if (holder == NULL)
		return;

	/* --- the off hand: a shield --- */
	equipment = lf_entity_get_equipment(holder);
	off = equipment != NULL ? lf_equip_table_get_item(equipment, LF_EQUIP_SLOT_LEFT_HAND) : NULL;
	shape = lf_fp_widgets_shield_shape_for_item(off);
	if (shape != LF_FP_SHIELD_SHAPE_NONE) {
		if (shield_widget) {
			self->shield = shape;
			lf_fp_widgets_material_color(lf_item_get_material(off), self->shield_rgb);
		}
		if (weapon_widget)
			self->shield_condition = condition_of(off);
	}

	/* --- or a light, when the hand is free --- */
	if (torch && shape == LF_FP_SHIELD_SHAPE_NONE &&
	    (weapon == NULL || (!lf_item_is_two_handed(weapon) &&
	                        lf_item_get_weapon_type(weapon) != LF_WEAPON_TYPE_BOW)))
		self->light = carried_light(holder);

	/* --- the condition widget --- */
	if (weapon_widget && weapon != NULL)
		self->weapon_condition = condition_of(weapon);

	/* --- motion: the guard and the walking bob --- */
	if (swinging)
		self->guard = MIN(1.0f, self->guard + dt * LF_FP_WIDGETS_GUARD_SPEED);
	else
		self->guard = MAX(0.0f, self->guard - dt * LF_FP_WIDGETS_GUARD_SPEED);
	if (bobbing && moving && !swinging) {
		self->bob_phase = fmodf(self->bob_phase + dt * BOB_FREQUENCY * 2.0f * (gfloat)G_PI,
		                        2.0f * (gfloat)G_PI);
		self->bob_weight = MIN(1.0f, self->bob_weight + dt * BOB_SETTLE);
	} else {
		self->bob_weight = MAX(0.0f, self->bob_weight - dt * BOB_SETTLE);
	}
}

void
lf_fp_widgets_update(
	LfFpWidgets *self,
	LfSession   *session,
	gfloat       dt,
	gboolean     moving
){
	LfMelee *melee;
	LfPlayer *player;

	g_return_if_fail(LF_IS_FP_WIDGETS(self));
	g_return_if_fail(LF_IS_SESSION(session));

	/* scripts and tests find the widgets presenting a session */
	if (g_object_get_data(G_OBJECT(session), SESSION_KEY) != self)
		g_object_set_data_full(G_OBJECT(session), SESSION_KEY, g_object_ref(self),
		                       g_object_unref);
	player = lf_session_get_player(session);
	melee = lf_session_get_melee(session);
	/* a sheathed weapon lowers both hands */
	if (player == NULL || melee == NULL || !lf_melee_is_ready(melee)) {
		lf_fp_widgets_update_state(self, NULL, NULL, FALSE, FALSE, dt, moving);
		return;
	}
	lf_fp_widgets_update_state(self, LF_ENTITY(player), lf_melee_get_weapon(melee),
	                           lf_melee_is_left_hand(melee), lf_melee_is_swinging(melee),
	                           dt, moving);
}

void
lf_fp_widgets_set_visible(
	LfFpWidgets *self,
	gboolean     visible
){
	g_return_if_fail(LF_IS_FP_WIDGETS(self));

	self->visible = visible;
}

LfFpShieldShape
lf_fp_widgets_get_shield_shape(LfFpWidgets *self)
{
	g_return_val_if_fail(LF_IS_FP_WIDGETS(self), LF_FP_SHIELD_SHAPE_NONE);

	return self->shield;
}

void
lf_fp_widgets_get_shield_color(
	LfFpWidgets *self,
	gfloat      *rgb
){
	g_return_if_fail(LF_IS_FP_WIDGETS(self));
	g_return_if_fail(rgb != NULL);

	memcpy(rgb, self->shield_rgb, sizeof(self->shield_rgb));
}

gfloat
lf_fp_widgets_get_guard(LfFpWidgets *self)
{
	g_return_val_if_fail(LF_IS_FP_WIDGETS(self), 0.0f);

	return self->guard;
}

LfFpLightKind
lf_fp_widgets_get_light_kind(LfFpWidgets *self)
{
	g_return_val_if_fail(LF_IS_FP_WIDGETS(self), LF_FP_LIGHT_KIND_NONE);

	return self->light;
}

gfloat
lf_fp_widgets_get_light_flicker(LfFpWidgets *self)
{
	g_return_val_if_fail(LF_IS_FP_WIDGETS(self), 1.0f);

	return self->light != LF_FP_LIGHT_KIND_NONE ? lf_fp_widgets_flicker(self->time) : 1.0f;
}

gboolean
lf_fp_widgets_get_off_hand_left(LfFpWidgets *self)
{
	g_return_val_if_fail(LF_IS_FP_WIDGETS(self), TRUE);

	return self->off_left;
}

gfloat
lf_fp_widgets_get_weapon_condition(LfFpWidgets *self)
{
	g_return_val_if_fail(LF_IS_FP_WIDGETS(self), -1.0f);

	return self->weapon_condition;
}

gfloat
lf_fp_widgets_get_shield_condition(LfFpWidgets *self)
{
	g_return_val_if_fail(LF_IS_FP_WIDGETS(self), -1.0f);

	return self->shield_condition;
}

/* ------------------------------------------------------------------ */
/* drawing                                                              */

/* the classic view stretched to the window, the off side mirrored */
typedef struct {
	gfloat   sx;
	gfloat   sy;
	gfloat   width;
	gboolean mirror;   /* the off hand is on the right */
	gfloat   lift;     /* screen pixels up (a large HUD) */
} View;

static GrlVector2
at(
	const View *view,
	gfloat      x,
	gfloat      y
){
	GrlVector2 p;

	p.x = (view->mirror ? CLASSIC_WIDTH - x : x) * view->sx;
	p.y = y * view->sy - view->lift;
	return p;
}

static GrlColor
rgba(
	gfloat r,
	gfloat g,
	gfloat b,
	gfloat a
){
	GrlColor c;

	c.r = (guint8)(CLAMP(r, 0.0f, 1.0f) * 255.0f + 0.5f);
	c.g = (guint8)(CLAMP(g, 0.0f, 1.0f) * 255.0f + 0.5f);
	c.b = (guint8)(CLAMP(b, 0.0f, 1.0f) * 255.0f + 0.5f);
	c.a = (guint8)(CLAMP(a, 0.0f, 1.0f) * 255.0f + 0.5f);
	return c;
}

/* a triangle whatever its winding (raylib culls one) */
static void
tri(
	const GrlVector2 *a,
	const GrlVector2 *b,
	const GrlVector2 *c,
	const GrlColor   *color
){
	grl_draw_triangle(a, b, c, color);
	grl_draw_triangle(a, c, b, color);
}

/* a filled polygon of classic points around (@cx, @cy) */
static void
polygon(
	const View   *view,
	gfloat        cx,
	gfloat        cy,
	const gfloat *points,
	guint         n,
	gfloat        scale,
	const GrlColor *color
){
	GrlVector2 centre;
	guint i;

	centre = at(view, cx, cy);
	for (i = 0; i < n; i++) {
		GrlVector2 a;
		GrlVector2 b;
		guint j;

		j = (i + 1) % n;
		a = at(view, cx + points[i * 2] * scale, cy + points[i * 2 + 1] * scale);
		b = at(view, cx + points[j * 2] * scale, cy + points[j * 2 + 1] * scale);
		tri(&centre, &a, &b, color);
	}
}

/* the outline of the same polygon, @thickness classic pixels */
static void
polygon_rim(
	const View     *view,
	gfloat          cx,
	gfloat          cy,
	const gfloat   *points,
	guint           n,
	gfloat          thickness,
	const GrlColor *color
){
	guint i;

	for (i = 0; i < n; i++) {
		GrlVector2 a;
		GrlVector2 b;
		guint j;

		j = (i + 1) % n;
		a = at(view, cx + points[i * 2], cy + points[i * 2 + 1]);
		b = at(view, cx + points[j * 2], cy + points[j * 2 + 1]);
		grl_draw_line_ex(&a, &b, thickness * view->sx, color);
	}
}

/* an ellipse of classic radii at a classic point */
static void
ellipse(
	const View     *view,
	gfloat          x,
	gfloat          y,
	gfloat          rx,
	gfloat          ry,
	const GrlColor *color
){
	GrlVector2 p;

	p = at(view, x, y);
	grl_draw_ellipse((gint)p.x, (gint)p.y, MAX(rx * view->sx, 1.0f), MAX(ry * view->sy, 1.0f),
	                 color);
}

/*
 * draw_shield:
 * The face in the material's colour, a darker rim, a lighter sheen at
 * the top and a metal boss; round shapes are ellipses, kite and tower
 * polygons.
 */
static void
draw_shield(
	LfFpWidgets *self,
	const View  *view
){
	static const gfloat kite[] = {
		-42.0f, -62.0f, 42.0f, -62.0f, 48.0f, -24.0f, 0.0f, 78.0f, -48.0f, -24.0f
	};
	static const gfloat tower[] = {
		-44.0f, -84.0f, 44.0f, -84.0f, 48.0f, -76.0f, 48.0f, 60.0f, -48.0f, 60.0f, -48.0f, -76.0f
	};
	GrlColor face;
	GrlColor rim;
	GrlColor sheen;
	GrlColor boss;
	gfloat cx;
	gfloat cy;
	gfloat r;

	cx = SHIELD_REST_X + (SHIELD_GUARD_X - SHIELD_REST_X) * self->guard;
	cy = SHIELD_REST_Y + (SHIELD_GUARD_Y - SHIELD_REST_Y) * self->guard;
	if (self->bob_weight > 0.0f) {
		/* the off hand bobs against the weapon hand */
		cx -= sinf(self->bob_phase) * BOB_AMPLITUDE_X * self->bob_weight;
		cy += fabsf(cosf(self->bob_phase)) * BOB_AMPLITUDE_Y * self->bob_weight;
	}
	face = rgba(self->shield_rgb[0], self->shield_rgb[1], self->shield_rgb[2], 1.0f);
	rim = rgba(self->shield_rgb[0] * 0.55f, self->shield_rgb[1] * 0.55f,
	           self->shield_rgb[2] * 0.55f, 1.0f);
	sheen = rgba(1.0f, 1.0f, 1.0f, 0.14f);
	boss = rgba(0.78f, 0.76f, 0.70f, 1.0f);

	switch (self->shield) {
	case LF_FP_SHIELD_SHAPE_KITE:
		polygon(view, cx, cy, kite, G_N_ELEMENTS(kite) / 2, 1.0f, &rim);
		polygon(view, cx, cy, kite, G_N_ELEMENTS(kite) / 2, 0.88f, &face);
		polygon_rim(view, cx, cy, kite, G_N_ELEMENTS(kite) / 2, 3.0f, &rim);
		ellipse(view, cx - 10.0f, cy - 34.0f, 24.0f, 14.0f, &sheen);
		ellipse(view, cx, cy - 14.0f, 7.0f, 7.0f, &boss);
		break;
	case LF_FP_SHIELD_SHAPE_TOWER:
		polygon(view, cx, cy, tower, G_N_ELEMENTS(tower) / 2, 1.0f, &rim);
		polygon(view, cx, cy, tower, G_N_ELEMENTS(tower) / 2, 0.9f, &face);
		polygon_rim(view, cx, cy, tower, G_N_ELEMENTS(tower) / 2, 3.0f, &rim);
		ellipse(view, cx - 12.0f, cy - 50.0f, 26.0f, 18.0f, &sheen);
		ellipse(view, cx, cy - 10.0f, 8.0f, 8.0f, &boss);
		break;
	case LF_FP_SHIELD_SHAPE_BUCKLER:
	case LF_FP_SHIELD_SHAPE_ROUND:
	default:
		r = self->shield == LF_FP_SHIELD_SHAPE_BUCKLER ? 32.0f : 50.0f;
		ellipse(view, cx, cy - r * 0.3f, r, r, &rim);
		ellipse(view, cx, cy - r * 0.3f, r * 0.88f, r * 0.88f, &face);
		ellipse(view, cx - r * 0.25f, cy - r * 0.62f, r * 0.5f, r * 0.3f, &sheen);
		ellipse(view, cx, cy - r * 0.3f, r * 0.22f, r * 0.22f, &boss);
		break;
	}
}

/* the flame: three layers, swaying and stretching with the flicker */
static void
draw_flame(
	LfFpWidgets *self,
	const View  *view,
	gfloat       x,
	gfloat       y,
	gfloat       size
){
	GrlColor outer;
	GrlColor mid;
	GrlColor core;
	GrlVector2 p;
	GrlColor glow_in;
	GrlColor glow_out;
	gfloat f;
	gfloat sway;

	f = lf_fp_widgets_flicker(self->time);
	sway = sinf((gfloat)self->time * 7.0f) * 1.5f * size;

	/* the glow around the flame, added */
	p = at(view, x, y - 8.0f * size);
	glow_in = rgba(1.0f, 0.62f, 0.25f, 0.30f * f);
	glow_out = rgba(1.0f, 0.5f, 0.2f, 0.0f);
	grl_draw_begin_blend_mode(GRL_BLEND_ADDITIVE);
	grl_draw_circle_gradient((gint)p.x, (gint)p.y, 46.0f * size * view->sx, &glow_in, &glow_out);
	grl_draw_end_blend_mode();

	outer = rgba(1.0f, 0.45f, 0.10f, 0.85f);
	mid = rgba(1.0f, 0.78f, 0.25f, 0.95f);
	core = rgba(1.0f, 0.97f, 0.85f, 1.0f);
	ellipse(view, x + sway * 0.5f, y - 10.0f * size * f, 8.0f * size, 15.0f * size * f, &outer);
	ellipse(view, x + sway * 0.3f, y - 8.0f * size * f, 5.0f * size, 10.0f * size * f, &mid);
	ellipse(view, x, y - 5.0f * size, 2.5f * size, 5.0f * size * f, &core);
}

/* a quad from a classic segment of a given width (the handle) */
static void
stick(
	const View     *view,
	gfloat          x0,
	gfloat          y0,
	gfloat          x1,
	gfloat          y1,
	gfloat          thickness,
	const GrlColor *color
){
	GrlVector2 a;
	GrlVector2 b;

	a = at(view, x0, y0);
	b = at(view, x1, y1);
	grl_draw_line_ex(&a, &b, thickness * view->sx, color);
}

static void
draw_light(
	LfFpWidgets *self,
	const View  *view
){
	static const gfloat frame[] = { -14.0f, -18.0f, 14.0f, -18.0f, 14.0f, 18.0f, -14.0f, 18.0f };
	static const gfloat pane[] = { -10.0f, -14.0f, 10.0f, -14.0f, 10.0f, 14.0f, -10.0f, 14.0f };
	GrlColor wood;
	GrlColor wrap;
	GrlColor metal;
	GrlColor glass;
	GrlColor wax;
	gfloat bx;
	gfloat by;
	gfloat f;

	bx = LIGHT_X;
	by = LIGHT_Y;
	if (self->bob_weight > 0.0f) {
		bx -= sinf(self->bob_phase) * BOB_AMPLITUDE_X * self->bob_weight;
		by += fabsf(cosf(self->bob_phase)) * BOB_AMPLITUDE_Y * self->bob_weight;
	}
	f = lf_fp_widgets_flicker(self->time);
	wood = rgba(0.36f, 0.22f, 0.10f, 1.0f);
	wrap = rgba(0.18f, 0.12f, 0.08f, 1.0f);
	metal = rgba(0.22f, 0.22f, 0.24f, 1.0f);

	switch (self->light) {
	case LF_FP_LIGHT_KIND_LANTERN:
		/* a bail, a dark frame, warm glass with bars */
		glass = rgba(1.0f, 0.78f, 0.42f, 0.75f * f);
		stick(view, bx, by, bx + 8.0f, by - 44.0f, 3.0f, &metal);
		polygon(view, bx + 12.0f, by - 66.0f, frame, 4, 1.0f, &metal);
		polygon(view, bx + 12.0f, by - 66.0f, pane, 4, 1.0f, &glass);
		stick(view, bx + 12.0f, by - 80.0f, bx + 12.0f, by - 52.0f, 1.5f, &metal);
		draw_flame(self, view, bx + 12.0f, by - 58.0f, 0.55f);
		break;
	case LF_FP_LIGHT_KIND_CANDLE:
		/* a holder plate, the candle, its small flame */
		wax = rgba(0.93f, 0.90f, 0.80f, 1.0f);
		ellipse(view, bx + 6.0f, by - 22.0f, 16.0f, 5.0f, &metal);
		stick(view, bx + 6.0f, by - 22.0f, bx + 6.0f, by - 52.0f, 7.0f, &wax);
		draw_flame(self, view, bx + 6.0f, by - 53.0f, 0.5f);
		break;
	case LF_FP_LIGHT_KIND_TORCH:
	default:
		/* a tilted handle, the wrapping, a large flame */
		stick(view, bx, by + 6.0f, bx + 16.0f, by - 60.0f, 8.0f, &wood);
		stick(view, bx + 14.0f, by - 52.0f, bx + 17.0f, by - 66.0f, 11.0f, &wrap);
		draw_flame(self, view, bx + 17.0f, by - 68.0f, 1.0f);
		break;
	}
}

/* one condition bar: a dark trough, filled from the bottom */
static void
draw_bar(
	gfloat x,
	gfloat y,
	gfloat w,
	gfloat h,
	gfloat fraction
){
	GrlRectangle trough;
	GrlRectangle fill;
	GrlColor dark;
	GrlColor color;
	gfloat rgb[3];

	trough.x = x;
	trough.y = y;
	trough.width = w;
	trough.height = h;
	dark = rgba(0.0f, 0.0f, 0.0f, 0.55f);
	grl_draw_rectangle_rec(&trough, &dark);
	lf_fp_widgets_condition_color(fraction, rgb);
	color = rgba(rgb[0], rgb[1], rgb[2], 0.9f);
	fill.x = x + 1.0f;
	fill.width = MAX(w - 2.0f, 1.0f);
	fill.height = MAX((h - 2.0f) * CLAMP(fraction, 0.0f, 1.0f), 0.0f);
	fill.y = y + h - 1.0f - fill.height;
	if (fill.height > 0.0f)
		grl_draw_rectangle_rec(&fill, &color);
}

void
lf_fp_widgets_draw(
	LfFpWidgets *self,
	gint         width,
	gint         height,
	gfloat       bottom_offset
){
	View view;

	g_return_if_fail(LF_IS_FP_WIDGETS(self));

	if (!self->visible || width <= 0 || height <= 0)
		return;
	view.sx = (gfloat)width / CLASSIC_WIDTH;
	view.sy = (gfloat)height / CLASSIC_HEIGHT;
	view.width = (gfloat)width;
	view.mirror = !self->off_left;
	view.lift = isfinite(bottom_offset) && bottom_offset > 0.0f ? bottom_offset : 0.0f;

	if (self->shield != LF_FP_SHIELD_SHAPE_NONE)
		draw_shield(self, &view);
	else if (self->light != LF_FP_LIGHT_KIND_NONE)
		draw_light(self, &view);

	/* the condition bars on the weapon's side, above the HUD's row */
	if (self->weapon_condition >= 0.0f || self->shield_condition >= 0.0f) {
		gfloat s;
		gfloat w;
		gfloat h;
		gfloat x;
		gfloat y;

		s = MIN(view.sx, view.sy);
		w = 4.0f * s;
		h = 36.0f * s;
		x = view.mirror ? 8.0f * s : (gfloat)width - 8.0f * s - w;
		y = (gfloat)height * 0.62f - view.lift;
		/* the HUD layout's place: left to right from its corner */
		if (self->bars_placed) {
			if (!(self->bars_at[2] > 0.0f))
				return;
			s = self->bars_at[2];
			w = 4.0f * s;
			h = 36.0f * s;
			x = self->bars_at[0];
			y = self->bars_at[1];
			view.mirror = TRUE;
		}
		if (self->weapon_condition >= 0.0f) {
			draw_bar(x, y, w, h, self->weapon_condition);
			x += view.mirror ? w + 3.0f * s : -(w + 3.0f * s);
		}
		if (self->shield_condition >= 0.0f)
			draw_bar(x, y, w, h, self->shield_condition);
	}
}

/* ------------------------------------------------------------------ */
/* GObject                                                              */

static void
lf_fp_widgets_dispose(GObject *object)
{
	g_clear_object(&LF_FP_WIDGETS(object)->config);

	G_OBJECT_CLASS(lf_fp_widgets_parent_class)->dispose(object);
}

static void
lf_fp_widgets_class_init(LfFpWidgetsClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_fp_widgets_dispose;
}

static void
lf_fp_widgets_init(LfFpWidgets *self)
{
	self->visible = TRUE;
	self->off_left = TRUE;
	self->shield = LF_FP_SHIELD_SHAPE_NONE;
	self->light = LF_FP_LIGHT_KIND_NONE;
	self->weapon_condition = -1.0f;
	self->shield_condition = -1.0f;
}

LfFpWidgets *
lf_fp_widgets_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return (LfFpWidgets *)g_object_get_data(G_OBJECT(session), SESSION_KEY);
}

gboolean
lf_fp_widgets_measure_bars(
	LfFpWidgets *self,
	gfloat       scale,
	gfloat      *width,
	gfloat      *height
){
	guint count;

	g_return_val_if_fail(LF_IS_FP_WIDGETS(self), FALSE);

	count = (self->weapon_condition >= 0.0f ? 1u : 0u) + (self->shield_condition >= 0.0f ? 1u : 0u);
	if (!self->visible || count == 0) {
		*width = 0.0f;
		*height = 0.0f;
		return FALSE;
	}
	*width = (gfloat)count * 4.0f * scale + (gfloat)(count - 1u) * 3.0f * scale;
	*height = 36.0f * scale;
	return TRUE;
}

void
lf_fp_widgets_place_bars(
	LfFpWidgets *self,
	gboolean     placed,
	gfloat       x,
	gfloat       y,
	gfloat       scale
){
	g_return_if_fail(LF_IS_FP_WIDGETS(self));

	self->bars_placed = placed;
	self->bars_at[0] = x;
	self->bars_at[1] = y;
	self->bars_at[2] = scale;
}
