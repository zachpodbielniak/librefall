/*
 * lf-ui-frame.c - the frame of the WoW-style UI frame model
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A frame is a node of the UI tree owned by LfUiManager: identity,
 * parent/children, strata and level, anchors resolved to a rectangle
 * by the manager's layout pass, scale and alpha, shown state, input
 * flags, script slots and event registrations.  See docs/ui/frames.org.
 */

#include "librefall.h"
#include "ui/lf-ui-private.h"

#include <string.h>

/* one anchor: @point of this frame sits on @relative_point of
 * @relative_to (NULL = the parent) moved by (x, y) */
typedef struct {
	LfUiPoint  point;
	LfUiFrame *relative_to;   /* borrowed; dropped when it is destroyed */
	LfUiPoint  relative_point;
	gfloat     x;
	gfloat     y;
} LfUiAnchor;

/* one script slot */
typedef struct {
	LfUiScriptFunc func;
	gpointer       data;
	GDestroyNotify destroy;
} LfUiScriptSlot;

/* layout states of one pass */
enum {
	LAYOUT_DIRTY,
	LAYOUT_RESOLVING,
	LAYOUT_DONE
};

typedef struct {
	gchar          *name;
	gchar          *type_name;
	gchar          *owner;
	LfUiManager    *manager;     /* borrowed: the manager owns the frame */
	LfUiFrame      *parent;      /* borrowed */
	GPtrArray      *children;    /* borrowed pointers, in order */
	LfUiStrata      strata;
	gboolean        strata_set;
	gint            level;
	gboolean        level_set;
	LfUiAnchor      anchors[LF_UI_POINT_COUNT];
	guint           n_anchors;
	gfloat          width;
	gfloat          height;
	gfloat          scale;
	gfloat          alpha;
	gboolean        shown;
	gboolean        mouse_enabled;
	gboolean        keyboard_enabled;
	LfUiRect        rect;
	gboolean        rect_valid;
	guint           layout_state;
	LfUiScriptSlot  scripts[LF_UI_SCRIPT_COUNT];
	GHashTable     *events;      /* event name -> itself */
	guint64         serial;
	gboolean        destroyed;
} LfUiFramePrivate;

G_DEFINE_TYPE_WITH_PRIVATE(LfUiFrame, lf_ui_frame, G_TYPE_OBJECT)

#define PRIV(f) ((LfUiFramePrivate *)lf_ui_frame_get_instance_private(f))

/* --- GObject --- */

/* default hit test: inside the rectangle of the last layout */
static gboolean
lf_ui_frame_real_hit_test(
	LfUiFrame *self,
	gfloat     x,
	gfloat     y
){
	LfUiFramePrivate *priv;

	priv = PRIV(self);
	if (!priv->rect_valid)
		return FALSE;
	return x >= priv->rect.x && y >= priv->rect.y &&
	       x < priv->rect.x + priv->rect.width &&
	       y < priv->rect.y + priv->rect.height;
}

/* releases one script slot's user data */
static void
clear_slot(LfUiScriptSlot *slot)
{
	GDestroyNotify destroy;
	gpointer data;

	destroy = slot->destroy;
	data = slot->data;
	slot->func = NULL;
	slot->data = NULL;
	slot->destroy = NULL;
	if (destroy != NULL)
		destroy(data);
}

static void
lf_ui_frame_dispose(GObject *object)
{
	LfUiFrame *self;
	LfUiFramePrivate *priv;
	guint i;

	self = LF_UI_FRAME(object);
	priv = PRIV(self);
	for (i = 0; i < LF_UI_SCRIPT_COUNT; i++)
		clear_slot(&priv->scripts[i]);

	G_OBJECT_CLASS(lf_ui_frame_parent_class)->dispose(object);
}

static void
lf_ui_frame_finalize(GObject *object)
{
	LfUiFramePrivate *priv;

	priv = PRIV(LF_UI_FRAME(object));
	g_free(priv->name);
	g_free(priv->type_name);
	g_free(priv->owner);
	g_ptr_array_unref(priv->children);
	g_hash_table_unref(priv->events);

	G_OBJECT_CLASS(lf_ui_frame_parent_class)->finalize(object);
}

static void
lf_ui_frame_class_init(LfUiFrameClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_ui_frame_dispose;
	object_class->finalize = lf_ui_frame_finalize;

	klass->draw = NULL;
	klass->hit_test = lf_ui_frame_real_hit_test;
}

static void
lf_ui_frame_init(LfUiFrame *self)
{
	LfUiFramePrivate *priv;

	priv = PRIV(self);
	priv->children = g_ptr_array_new();
	priv->events = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	priv->strata = LF_UI_STRATA_MEDIUM;
	priv->scale = 1.0f;
	priv->alpha = 1.0f;
	priv->shown = TRUE;
	priv->type_name = g_strdup("Frame");
}

/* --- internal (lf-ui-private.h) --- */

void
lf_ui_frame_attach(
	LfUiFrame   *self,
	LfUiManager *manager,
	const gchar *name,
	const gchar *type_name,
	const gchar *owner,
	guint64      serial
){
	LfUiFramePrivate *priv;

	priv = PRIV(self);
	priv->manager = manager;
	g_free(priv->name);
	priv->name = g_strdup(name);
	g_free(priv->type_name);
	priv->type_name = g_strdup(type_name);
	g_free(priv->owner);
	priv->owner = g_strdup(owner);
	priv->serial = serial;
}

void
lf_ui_frame_detach(LfUiFrame *self)
{
	LfUiFramePrivate *priv;
	guint i;

	priv = PRIV(self);
	if (priv->destroyed)
		return;

	/* events first: they need the manager */
	lf_ui_frame_unregister_all_events(self);
	for (i = 0; i < LF_UI_SCRIPT_COUNT; i++)
		clear_slot(&priv->scripts[i]);

	if (priv->parent != NULL && !PRIV(priv->parent)->destroyed)
		g_ptr_array_remove(PRIV(priv->parent)->children, self);
	priv->parent = NULL;
	g_ptr_array_set_size(priv->children, 0);
	priv->n_anchors = 0;
	priv->rect_valid = FALSE;
	priv->manager = NULL;
	priv->destroyed = TRUE;
}

gboolean
lf_ui_frame_is_destroyed(LfUiFrame *self)
{
	return PRIV(self)->destroyed;
}

guint64
lf_ui_frame_get_serial(LfUiFrame *self)
{
	return PRIV(self)->serial;
}

void
lf_ui_frame_link_child(
	LfUiFrame *self,
	LfUiFrame *child
){
	g_ptr_array_add(PRIV(self)->children, child);
	PRIV(child)->parent = self;
}

gfloat
lf_ui_frame_get_effective_scale(LfUiFrame *self)
{
	gfloat scale;
	LfUiFrame *frame;

	scale = 1.0f;
	for (frame = self; frame != NULL; frame = PRIV(frame)->parent)
		scale *= PRIV(frame)->scale;
	return scale;
}

gfloat
lf_ui_frame_get_effective_alpha(LfUiFrame *self)
{
	gfloat alpha;
	LfUiFrame *frame;

	alpha = 1.0f;
	for (frame = self; frame != NULL; frame = PRIV(frame)->parent)
		alpha *= PRIV(frame)->alpha;
	return alpha;
}

void
lf_ui_frame_invalidate_layout(LfUiFrame *self)
{
	PRIV(self)->layout_state = LAYOUT_DIRTY;
}

void
lf_ui_frame_set_root_rect(
	LfUiFrame      *self,
	const LfUiRect *rect
){
	LfUiFramePrivate *priv;

	priv = PRIV(self);
	priv->rect = *rect;
	priv->rect_valid = TRUE;
	priv->layout_state = LAYOUT_DONE;
}

/* column (0 left, 1 centre, 2 right) and row (0 top, 1 middle,
 * 2 bottom) of a point; LfUiPoint runs row by row */
static guint
point_column(LfUiPoint point)
{
	return (guint)point % 3;
}

static guint
point_row(LfUiPoint point)
{
	return (guint)point / 3;
}

/* the position of @point on @rect */
static void
point_on_rect(
	const LfUiRect *rect,
	LfUiPoint       point,
	gfloat         *x,
	gfloat         *y
){
	*x = rect->x + rect->width * 0.5f * (gfloat)point_column(point);
	*y = rect->y + rect->height * 0.5f * (gfloat)point_row(point);
}

/* marks the frame unresolvable for this pass */
static gboolean
fail_layout(LfUiFramePrivate *priv)
{
	memset(&priv->rect, 0, sizeof(priv->rect));
	priv->rect_valid = FALSE;
	priv->layout_state = LAYOUT_DONE;
	return FALSE;
}

/*
 * lf_ui_frame_resolve:
 * WoW anchor semantics.  Every anchor pins one horizontal edge (left,
 * centre or right, from its point's column) and one vertical edge (top,
 * middle or bottom, from its row) to a point of the frame it is
 * anchored to.  Two opposite edges stretch the frame; otherwise the
 * frame's own size (scaled) extends from the pinned edge.  A frame with
 * no anchors sits at its parent's top-left corner.  Relative frames
 * resolve first; meeting a frame that is still resolving is a cycle.
 */
gboolean
lf_ui_frame_resolve(LfUiFrame *self)
{
	LfUiFramePrivate *priv;
	LfUiAnchor implicit;
	const LfUiAnchor *anchors;
	guint n_anchors;
	gfloat scale;
	gfloat width;
	gfloat height;
	gfloat edge_x[3];
	gfloat edge_y[3];
	gboolean has_x[3];
	gboolean has_y[3];
	guint i;

	priv = PRIV(self);
	if (priv->layout_state == LAYOUT_DONE)
		return priv->rect_valid;
	if (priv->layout_state == LAYOUT_RESOLVING)
		return FALSE;   /* a cycle; the frame on the stack fails too */
	priv->layout_state = LAYOUT_RESOLVING;

	/* own size in canvas units: explicit, else intrinsic (font strings) */
	scale = lf_ui_frame_get_effective_scale(self);
	width = priv->width;
	height = priv->height;
	if (width <= 0.0f && height <= 0.0f && LF_IS_UI_FONT_STRING(self))
		lf_ui_font_string_measure(LF_UI_FONT_STRING(self), &width, &height);
	width *= scale;
	height *= scale;

	/* no anchors: the parent's top-left corner */
	anchors = priv->anchors;
	n_anchors = priv->n_anchors;
	if (n_anchors == 0) {
		if (priv->parent == NULL)
			return fail_layout(priv);
		implicit.point = LF_UI_POINT_TOP_LEFT;
		implicit.relative_to = NULL;
		implicit.relative_point = LF_UI_POINT_TOP_LEFT;
		implicit.x = 0.0f;
		implicit.y = 0.0f;
		anchors = &implicit;
		n_anchors = 1;
	}

	/* pin edges */
	memset(edge_x, 0, sizeof(edge_x));
	memset(edge_y, 0, sizeof(edge_y));
	memset(has_x, 0, sizeof(has_x));
	memset(has_y, 0, sizeof(has_y));
	for (i = 0; i < n_anchors; i++) {
		LfUiFrame *relative;
		gfloat px;
		gfloat py;

		relative = anchors[i].relative_to != NULL ? anchors[i].relative_to : priv->parent;
		if (relative == NULL || PRIV(relative)->destroyed || !lf_ui_frame_resolve(relative))
			return fail_layout(priv);
		point_on_rect(&PRIV(relative)->rect, anchors[i].relative_point, &px, &py);
		edge_x[point_column(anchors[i].point)] = px + anchors[i].x * scale;
		has_x[point_column(anchors[i].point)] = TRUE;
		edge_y[point_row(anchors[i].point)] = py + anchors[i].y * scale;
		has_y[point_row(anchors[i].point)] = TRUE;
	}

	/* horizontal: left+right stretch, else extend from the pinned edge */
	if (has_x[0] && has_x[2]) {
		priv->rect.x = edge_x[0];
		priv->rect.width = MAX(0.0f, edge_x[2] - edge_x[0]);
	} else if (has_x[0]) {
		priv->rect.x = edge_x[0];
		priv->rect.width = width;
	} else if (has_x[2]) {
		priv->rect.x = edge_x[2] - width;
		priv->rect.width = width;
	} else {
		priv->rect.x = edge_x[1] - width * 0.5f;
		priv->rect.width = width;
	}

	/* vertical, the same with top/middle/bottom */
	if (has_y[0] && has_y[2]) {
		priv->rect.y = edge_y[0];
		priv->rect.height = MAX(0.0f, edge_y[2] - edge_y[0]);
	} else if (has_y[0]) {
		priv->rect.y = edge_y[0];
		priv->rect.height = height;
	} else if (has_y[2]) {
		priv->rect.y = edge_y[2] - height;
		priv->rect.height = height;
	} else {
		priv->rect.y = edge_y[1] - height * 0.5f;
		priv->rect.height = height;
	}

	priv->rect_valid = TRUE;
	priv->layout_state = LAYOUT_DONE;
	return TRUE;
}

void
lf_ui_frame_drop_anchors_to(
	LfUiFrame *self,
	LfUiFrame *target
){
	LfUiFramePrivate *priv;
	guint i;
	guint kept;

	priv = PRIV(self);
	kept = 0;
	for (i = 0; i < priv->n_anchors; i++) {
		if (priv->anchors[i].relative_to == target)
			continue;
		priv->anchors[kept++] = priv->anchors[i];
	}
	priv->n_anchors = kept;
}

/* --- identity and tree --- */

const gchar *
lf_ui_frame_get_name(LfUiFrame *self)
{
	g_return_val_if_fail(LF_IS_UI_FRAME(self), NULL);

	return PRIV(self)->name;
}

const gchar *
lf_ui_frame_get_type_name(LfUiFrame *self)
{
	g_return_val_if_fail(LF_IS_UI_FRAME(self), NULL);

	return PRIV(self)->type_name;
}

const gchar *
lf_ui_frame_get_owner(LfUiFrame *self)
{
	g_return_val_if_fail(LF_IS_UI_FRAME(self), NULL);

	return PRIV(self)->owner;
}

LfUiManager *
lf_ui_frame_get_manager(LfUiFrame *self)
{
	g_return_val_if_fail(LF_IS_UI_FRAME(self), NULL);

	return PRIV(self)->manager;
}

LfUiFrame *
lf_ui_frame_get_parent(LfUiFrame *self)
{
	g_return_val_if_fail(LF_IS_UI_FRAME(self), NULL);

	return PRIV(self)->parent;
}

/* TRUE when @ancestor is @frame or one of its ancestors */
static gboolean
is_ancestor_or_self(
	LfUiFrame *ancestor,
	LfUiFrame *frame
){
	for (; frame != NULL; frame = PRIV(frame)->parent) {
		if (frame == ancestor)
			return TRUE;
	}
	return FALSE;
}

/*
 * lf_ui_frame_set_parent:
 * The root and destroyed frames cannot move; a parent must belong to
 * the same manager and must not be the frame or one of its
 * descendants.  Refusals warn, they are programming errors.
 */
void
lf_ui_frame_set_parent(
	LfUiFrame *self,
	LfUiFrame *parent
){
	LfUiFramePrivate *priv;

	g_return_if_fail(LF_IS_UI_FRAME(self));
	g_return_if_fail(parent == NULL || LF_IS_UI_FRAME(parent));

	priv = PRIV(self);
	if (priv->destroyed || priv->manager == NULL || priv->parent == NULL) {
		g_warning("lf_ui_frame_set_parent: %s cannot be re-parented",
		          priv->name != NULL ? priv->name : priv->type_name);
		return;
	}
	if (parent == NULL)
		parent = lf_ui_manager_get_root(priv->manager);
	if (PRIV(parent)->manager != priv->manager) {
		g_warning("lf_ui_frame_set_parent: the parent belongs to another UI manager");
		return;
	}
	if (is_ancestor_or_self(self, parent)) {
		g_warning("lf_ui_frame_set_parent: %s cannot become its own ancestor",
		          priv->name != NULL ? priv->name : priv->type_name);
		return;
	}
	if (parent == priv->parent)
		return;

	g_ptr_array_remove(PRIV(priv->parent)->children, self);
	lf_ui_frame_link_child(parent, self);
}

guint
lf_ui_frame_get_child_count(LfUiFrame *self)
{
	g_return_val_if_fail(LF_IS_UI_FRAME(self), 0);

	return PRIV(self)->children->len;
}

LfUiFrame *
lf_ui_frame_get_child(
	LfUiFrame *self,
	guint      index
){
	LfUiFramePrivate *priv;

	g_return_val_if_fail(LF_IS_UI_FRAME(self), NULL);

	priv = PRIV(self);
	if (index >= priv->children->len)
		return NULL;
	return (LfUiFrame *)g_ptr_array_index(priv->children, index);
}

/* --- layering --- */

/*
 * lf_ui_frame_get_strata:
 * Own when set, else inherited from the nearest ancestor that set one;
 * the root's own stratum (background) is not inherited, so top-level
 * frames default to medium.
 */
LfUiStrata
lf_ui_frame_get_strata(LfUiFrame *self)
{
	LfUiFrame *frame;

	g_return_val_if_fail(LF_IS_UI_FRAME(self), LF_UI_STRATA_MEDIUM);

	if (PRIV(self)->parent == NULL)
		return PRIV(self)->strata_set ? PRIV(self)->strata : LF_UI_STRATA_MEDIUM;
	for (frame = self; PRIV(frame)->parent != NULL; frame = PRIV(frame)->parent) {
		if (PRIV(frame)->strata_set)
			return PRIV(frame)->strata;
	}
	return LF_UI_STRATA_MEDIUM;
}

void
lf_ui_frame_set_strata(
	LfUiFrame  *self,
	LfUiStrata  strata
){
	g_return_if_fail(LF_IS_UI_FRAME(self));
	g_return_if_fail((gint)strata >= (gint)LF_UI_STRATA_BACKGROUND &&
	                 (gint)strata <= (gint)LF_UI_STRATA_TOOLTIP);

	PRIV(self)->strata = strata;
	PRIV(self)->strata_set = TRUE;
}

/* the level: own when set, else the parent's level + 1 (root: 0) */
gint
lf_ui_frame_get_level(LfUiFrame *self)
{
	LfUiFramePrivate *priv;

	g_return_val_if_fail(LF_IS_UI_FRAME(self), 0);

	priv = PRIV(self);
	if (priv->level_set)
		return priv->level;
	if (priv->parent == NULL)
		return 0;
	return lf_ui_frame_get_level(priv->parent) + 1;
}

/* adds @delta to the own levels in the subtree under @self */
static void
shift_child_levels(
	LfUiFrame *self,
	gint       delta
){
	LfUiFramePrivate *priv;
	guint i;

	priv = PRIV(self);
	for (i = 0; i < priv->children->len; i++) {
		LfUiFrame *child;

		child = (LfUiFrame *)g_ptr_array_index(priv->children, i);
		if (PRIV(child)->level_set)
			PRIV(child)->level += delta;
		shift_child_levels(child, delta);
	}
}

/*
 * lf_ui_frame_set_level:
 * Descendants with their own level move by the same amount (WoW's
 * SetFrameLevel): a child raised above its siblings ("panel + 5")
 * stays that far above its parent when a window is raised, instead of
 * keeping an absolute level that another window's frames can pass.
 */
void
lf_ui_frame_set_level(
	LfUiFrame *self,
	gint       level
){
	gint delta;

	g_return_if_fail(LF_IS_UI_FRAME(self));

	delta = level - lf_ui_frame_get_level(self);
	PRIV(self)->level = level;
	PRIV(self)->level_set = TRUE;
	if (delta != 0)
		shift_child_levels(self, delta);
}

/* --- anchors --- */

void
lf_ui_frame_set_point(
	LfUiFrame *self,
	LfUiPoint  point,
	LfUiFrame *relative_to,
	LfUiPoint  relative_point,
	gfloat     x,
	gfloat     y
){
	LfUiFramePrivate *priv;
	LfUiAnchor *anchor;
	guint i;

	g_return_if_fail(LF_IS_UI_FRAME(self));
	g_return_if_fail(relative_to == NULL || LF_IS_UI_FRAME(relative_to));
	g_return_if_fail((guint)point < LF_UI_POINT_COUNT);
	g_return_if_fail((guint)relative_point < LF_UI_POINT_COUNT);
	g_return_if_fail(relative_to != self);

	/* replace the anchor of the same point, else append */
	priv = PRIV(self);
	anchor = NULL;
	for (i = 0; i < priv->n_anchors; i++) {
		if (priv->anchors[i].point == point)
			anchor = &priv->anchors[i];
	}
	if (anchor == NULL)
		anchor = &priv->anchors[priv->n_anchors++];

	anchor->point = point;
	anchor->relative_to = relative_to;
	anchor->relative_point = relative_point;
	anchor->x = x;
	anchor->y = y;
}

void
lf_ui_frame_set_all_points(
	LfUiFrame *self,
	LfUiFrame *relative_to
){
	g_return_if_fail(LF_IS_UI_FRAME(self));
	g_return_if_fail(relative_to == NULL || LF_IS_UI_FRAME(relative_to));

	PRIV(self)->n_anchors = 0;
	lf_ui_frame_set_point(self, LF_UI_POINT_TOP_LEFT, relative_to,
	                      LF_UI_POINT_TOP_LEFT, 0.0f, 0.0f);
	lf_ui_frame_set_point(self, LF_UI_POINT_BOTTOM_RIGHT, relative_to,
	                      LF_UI_POINT_BOTTOM_RIGHT, 0.0f, 0.0f);
}

void
lf_ui_frame_clear_all_points(LfUiFrame *self)
{
	g_return_if_fail(LF_IS_UI_FRAME(self));

	PRIV(self)->n_anchors = 0;
}

guint
lf_ui_frame_get_point_count(LfUiFrame *self)
{
	g_return_val_if_fail(LF_IS_UI_FRAME(self), 0);

	return PRIV(self)->n_anchors;
}

gboolean
lf_ui_frame_get_point(
	LfUiFrame  *self,
	guint       index,
	LfUiPoint  *point,
	LfUiFrame **relative_to,
	LfUiPoint  *relative_point,
	gfloat     *x,
	gfloat     *y
){
	LfUiFramePrivate *priv;
	const LfUiAnchor *anchor;

	g_return_val_if_fail(LF_IS_UI_FRAME(self), FALSE);

	priv = PRIV(self);
	if (index >= priv->n_anchors)
		return FALSE;
	anchor = &priv->anchors[index];
	if (point != NULL)
		*point = anchor->point;
	if (relative_to != NULL)
		*relative_to = anchor->relative_to;
	if (relative_point != NULL)
		*relative_point = anchor->relative_point;
	if (x != NULL)
		*x = anchor->x;
	if (y != NULL)
		*y = anchor->y;
	return TRUE;
}

/* --- size, scale, alpha --- */

void
lf_ui_frame_set_size(
	LfUiFrame *self,
	gfloat     width,
	gfloat     height
){
	g_return_if_fail(LF_IS_UI_FRAME(self));

	PRIV(self)->width = MAX(0.0f, width);
	PRIV(self)->height = MAX(0.0f, height);
}

void
lf_ui_frame_get_size(
	LfUiFrame *self,
	gfloat    *width,
	gfloat    *height
){
	g_return_if_fail(LF_IS_UI_FRAME(self));

	if (width != NULL)
		*width = PRIV(self)->width;
	if (height != NULL)
		*height = PRIV(self)->height;
}

void
lf_ui_frame_set_scale(
	LfUiFrame *self,
	gfloat     scale
){
	g_return_if_fail(LF_IS_UI_FRAME(self));
	g_return_if_fail(scale > 0.0f);

	PRIV(self)->scale = scale;
}

gfloat
lf_ui_frame_get_scale(LfUiFrame *self)
{
	g_return_val_if_fail(LF_IS_UI_FRAME(self), 1.0f);

	return PRIV(self)->scale;
}

void
lf_ui_frame_set_alpha(
	LfUiFrame *self,
	gfloat     alpha
){
	g_return_if_fail(LF_IS_UI_FRAME(self));

	PRIV(self)->alpha = CLAMP(alpha, 0.0f, 1.0f);
}

gfloat
lf_ui_frame_get_alpha(LfUiFrame *self)
{
	g_return_val_if_fail(LF_IS_UI_FRAME(self), 1.0f);

	return PRIV(self)->alpha;
}

/* --- visibility --- */

/*
 * notify_visibility:
 * Runs OnShow / OnHide on @frame and on every descendant whose own
 * shown flag is set (those are the frames whose visibility changed).
 * The children are copied first: a handler may re-parent or destroy.
 */
static void
notify_visibility(
	LfUiFrame  *frame,
	LfUiScript  slot
){
	g_autoptr(GPtrArray) children = NULL;
	guint i;

	g_object_ref(frame);
	lf_ui_frame_run_script(frame, slot, NULL);
	children = g_ptr_array_new_with_free_func(g_object_unref);
	for (i = 0; i < PRIV(frame)->children->len; i++)
		g_ptr_array_add(children, g_object_ref(g_ptr_array_index(PRIV(frame)->children, i)));
	for (i = 0; i < children->len; i++) {
		LfUiFrame *child;

		child = (LfUiFrame *)g_ptr_array_index(children, i);
		if (PRIV(child)->shown && !PRIV(child)->destroyed)
			notify_visibility(child, slot);
	}
	g_object_unref(frame);
}

void
lf_ui_frame_show(LfUiFrame *self)
{
	LfUiFramePrivate *priv;

	g_return_if_fail(LF_IS_UI_FRAME(self));

	priv = PRIV(self);
	if (priv->shown)
		return;
	priv->shown = TRUE;
	if (lf_ui_frame_is_visible(self))
		notify_visibility(self, LF_UI_SCRIPT_ON_SHOW);
}

void
lf_ui_frame_hide(LfUiFrame *self)
{
	LfUiFramePrivate *priv;
	gboolean was_visible;

	g_return_if_fail(LF_IS_UI_FRAME(self));

	priv = PRIV(self);
	if (!priv->shown)
		return;
	was_visible = lf_ui_frame_is_visible(self);
	priv->shown = FALSE;
	if (was_visible)
		notify_visibility(self, LF_UI_SCRIPT_ON_HIDE);
}

gboolean
lf_ui_frame_is_shown(LfUiFrame *self)
{
	g_return_val_if_fail(LF_IS_UI_FRAME(self), FALSE);

	return PRIV(self)->shown;
}

gboolean
lf_ui_frame_is_visible(LfUiFrame *self)
{
	LfUiFrame *frame;

	g_return_val_if_fail(LF_IS_UI_FRAME(self), FALSE);

	if (PRIV(self)->destroyed || PRIV(self)->manager == NULL)
		return FALSE;
	for (frame = self; frame != NULL; frame = PRIV(frame)->parent) {
		if (!PRIV(frame)->shown)
			return FALSE;
	}
	return TRUE;
}

/* --- input flags --- */

void
lf_ui_frame_set_mouse_enabled(
	LfUiFrame *self,
	gboolean   enabled
){
	g_return_if_fail(LF_IS_UI_FRAME(self));

	PRIV(self)->mouse_enabled = enabled ? TRUE : FALSE;
}

gboolean
lf_ui_frame_get_mouse_enabled(LfUiFrame *self)
{
	g_return_val_if_fail(LF_IS_UI_FRAME(self), FALSE);

	return PRIV(self)->mouse_enabled;
}

void
lf_ui_frame_set_keyboard_enabled(
	LfUiFrame *self,
	gboolean   enabled
){
	g_return_if_fail(LF_IS_UI_FRAME(self));

	PRIV(self)->keyboard_enabled = enabled ? TRUE : FALSE;
}

gboolean
lf_ui_frame_get_keyboard_enabled(LfUiFrame *self)
{
	g_return_val_if_fail(LF_IS_UI_FRAME(self), FALSE);

	return PRIV(self)->keyboard_enabled;
}

gboolean
lf_ui_frame_get_rect(
	LfUiFrame *self,
	LfUiRect  *out
){
	LfUiFramePrivate *priv;

	g_return_val_if_fail(LF_IS_UI_FRAME(self), FALSE);
	g_return_val_if_fail(out != NULL, FALSE);

	priv = PRIV(self);
	if (!priv->rect_valid) {
		memset(out, 0, sizeof(*out));
		return FALSE;
	}
	*out = priv->rect;
	return TRUE;
}

/* --- scripts --- */

/*
 * lf_ui_frame_set_script:
 * Replaces the slot's handler; the previous handler's data is released
 * at once, so a handler must not replace its own slot while it runs
 * unless its data outlives the call.  Destroyed frames take no new
 * handlers (the data is released immediately).
 */
void
lf_ui_frame_set_script(
	LfUiFrame      *self,
	LfUiScript      slot,
	LfUiScriptFunc  func,
	gpointer        user_data,
	GDestroyNotify  destroy
){
	LfUiFramePrivate *priv;
	LfUiScriptSlot *entry;

	g_return_if_fail(LF_IS_UI_FRAME(self));
	if ((guint)slot >= LF_UI_SCRIPT_COUNT || PRIV(self)->destroyed) {
		if (destroy != NULL)
			destroy(user_data);
		g_return_if_fail((guint)slot < LF_UI_SCRIPT_COUNT);
		return;
	}

	priv = PRIV(self);
	entry = &priv->scripts[slot];
	clear_slot(entry);
	if (func == NULL) {
		if (destroy != NULL)
			destroy(user_data);
		return;
	}
	entry->func = func;
	entry->data = user_data;
	entry->destroy = destroy;
}

gboolean
lf_ui_frame_has_script(
	LfUiFrame  *self,
	LfUiScript  slot
){
	g_return_val_if_fail(LF_IS_UI_FRAME(self), FALSE);
	g_return_val_if_fail((guint)slot < LF_UI_SCRIPT_COUNT, FALSE);

	return PRIV(self)->scripts[slot].func != NULL;
}

gboolean
lf_ui_frame_run_script(
	LfUiFrame   *self,
	LfUiScript   slot,
	LfHookEvent *args
){
	LfUiScriptSlot entry;

	g_return_val_if_fail(LF_IS_UI_FRAME(self), FALSE);
	g_return_val_if_fail((guint)slot < LF_UI_SCRIPT_COUNT, FALSE);

	entry = PRIV(self)->scripts[slot];
	if (entry.func == NULL)
		return FALSE;

	/* the frame stays alive while its handler runs */
	g_object_ref(self);
	entry.func(self, slot, args, entry.data);
	g_object_unref(self);
	return TRUE;
}

/* --- events --- */

void
lf_ui_frame_register_event(
	LfUiFrame   *self,
	const gchar *event
){
	LfUiFramePrivate *priv;

	g_return_if_fail(LF_IS_UI_FRAME(self));
	g_return_if_fail(event != NULL);

	priv = PRIV(self);
	if (priv->destroyed || priv->manager == NULL)
		return;
	if (g_hash_table_contains(priv->events, event))
		return;
	g_hash_table_add(priv->events, g_strdup(event));
	lf_ui_manager_track_event(priv->manager, self, event, TRUE);
}

gboolean
lf_ui_frame_unregister_event(
	LfUiFrame   *self,
	const gchar *event
){
	LfUiFramePrivate *priv;

	g_return_val_if_fail(LF_IS_UI_FRAME(self), FALSE);
	g_return_val_if_fail(event != NULL, FALSE);

	priv = PRIV(self);
	if (!g_hash_table_contains(priv->events, event))
		return FALSE;
	if (priv->manager != NULL)
		lf_ui_manager_track_event(priv->manager, self, event, FALSE);
	g_hash_table_remove(priv->events, event);
	return TRUE;
}

void
lf_ui_frame_unregister_all_events(LfUiFrame *self)
{
	LfUiFramePrivate *priv;
	g_autofree gpointer *keys = NULL;
	guint n_keys;
	guint i;

	g_return_if_fail(LF_IS_UI_FRAME(self));

	priv = PRIV(self);
	keys = g_hash_table_get_keys_as_array(priv->events, &n_keys);
	for (i = 0; i < n_keys; i++) {
		if (priv->manager != NULL)
			lf_ui_manager_track_event(priv->manager, self, (const gchar *)keys[i], FALSE);
	}
	g_hash_table_remove_all(priv->events);
}

gboolean
lf_ui_frame_is_event_registered(
	LfUiFrame   *self,
	const gchar *event
){
	g_return_val_if_fail(LF_IS_UI_FRAME(self), FALSE);
	g_return_val_if_fail(event != NULL, FALSE);

	return g_hash_table_contains(PRIV(self)->events, event);
}
