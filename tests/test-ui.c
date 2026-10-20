/*
 * test-ui.c - the UI frame model, the classic and modern skins and the
 * classic HUD
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: frames are laid out and drawn through a recording skin (no
 * graphics context); the classic skin reads a synthetic ARENA2 (fonts,
 * IMG, CIF, TEXTURE) and a synthetic mod overlay; the HUD runs against
 * a bare LfSession object (look, character, message signal).
 */

#include <librefall.h>
#include "ui/lf-ui-theme-private.h"
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-writer.h"

#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* a skin that records draw calls (no GPU)                             */
/* ------------------------------------------------------------------ */

#define TEST_TYPE_SKIN (test_skin_get_type())
G_DECLARE_FINAL_TYPE(TestSkin, test_skin, TEST, SKIN, GObject)

struct _TestSkin {
	GObject    parent_instance;
	GPtrArray *calls;   /* "texture SRC", "text TEXT", "fill" */
	guint      begins;
	guint      ends;
};

static void test_skin_iface_init(LfUiSkinInterface *iface);

G_DEFINE_TYPE_WITH_CODE(TestSkin, test_skin, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_UI_SKIN, test_skin_iface_init))

static void
test_skin_begin(
	LfUiSkin *skin,
	gint      w,
	gint      h
){
	(void)w;
	(void)h;
	TEST_SKIN(skin)->begins++;
}

static void
test_skin_end(LfUiSkin *skin)
{
	TEST_SKIN(skin)->ends++;
}

static void
test_skin_draw_texture(
	LfUiSkin       *skin,
	const gchar    *source,
	const LfUiRect *rect,
	const gfloat   *tint
){
	(void)rect;
	(void)tint;
	g_ptr_array_add(TEST_SKIN(skin)->calls, g_strdup_printf("texture %s", source));
}

static void
test_skin_draw_text(
	LfUiSkin       *skin,
	const gchar    *font,
	const gchar    *text,
	const LfUiRect *rect,
	LfUiJustify     justify,
	const gfloat   *color
){
	(void)font;
	(void)rect;
	(void)justify;
	(void)color;
	g_ptr_array_add(TEST_SKIN(skin)->calls, g_strdup_printf("text %s", text));
}

/* 6 units per byte, 8 high */
static gboolean
test_skin_measure_text(
	LfUiSkin    *skin,
	const gchar *font,
	const gchar *text,
	gfloat      *w,
	gfloat      *h
){
	(void)skin;
	(void)font;
	*w = 6.0f * (gfloat)strlen(text);
	*h = 8.0f;
	return TRUE;
}

static void
test_skin_draw_fill(
	LfUiSkin       *skin,
	const LfUiRect *rect,
	const gfloat   *color
){
	(void)rect;
	(void)color;
	g_ptr_array_add(TEST_SKIN(skin)->calls, g_strdup("fill"));
}

static void
test_skin_iface_init(LfUiSkinInterface *iface)
{
	iface->begin = test_skin_begin;
	iface->end = test_skin_end;
	iface->draw_texture = test_skin_draw_texture;
	iface->draw_text = test_skin_draw_text;
	iface->measure_text = test_skin_measure_text;
	iface->draw_fill = test_skin_draw_fill;
}

static void
test_skin_finalize(GObject *object)
{
	g_ptr_array_unref(TEST_SKIN(object)->calls);
	G_OBJECT_CLASS(test_skin_parent_class)->finalize(object);
}

static void
test_skin_class_init(TestSkinClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = test_skin_finalize;
}

static void
test_skin_init(TestSkin *self)
{
	self->calls = g_ptr_array_new_with_free_func(g_free);
}

/* ------------------------------------------------------------------ */
/* helpers                                                              */
/* ------------------------------------------------------------------ */

typedef struct {
	LfConfig    *config;
	LfHookBus   *hooks;
	LfUiManager *ui;
} Ui;

static void
ui_setup(
	Ui            *u,
	gconstpointer  data
){
	(void)data;
	u->config = lf_config_new();
	u->hooks = lf_hook_bus_new();
	u->ui = lf_ui_manager_new(u->config, u->hooks);
}

static void
ui_teardown(
	Ui            *u,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&u->ui);
	g_clear_object(&u->hooks);
	g_clear_object(&u->config);
}

/* creates a frame or fails the test */
static LfUiFrame *
make_frame(
	LfUiManager *ui,
	const gchar *type,
	const gchar *name,
	LfUiFrame   *parent
){
	g_autoptr(GError) error = NULL;
	LfUiFrame *frame;

	frame = lf_ui_manager_create_frame(ui, type, name, parent, NULL, &error);
	g_assert_no_error(error);
	g_assert_nonnull(frame);
	return frame;
}

static void
assert_rect(
	LfUiFrame *frame,
	gfloat     x,
	gfloat     y,
	gfloat     w,
	gfloat     h
){
	LfUiRect rect;

	g_assert_true(lf_ui_frame_get_rect(frame, &rect));
	g_assert_cmpfloat_with_epsilon(rect.x, x, 1e-4);
	g_assert_cmpfloat_with_epsilon(rect.y, y, 1e-4);
	g_assert_cmpfloat_with_epsilon(rect.width, w, 1e-4);
	g_assert_cmpfloat_with_epsilon(rect.height, h, 1e-4);
}

/* a script that appends "<slot nick>:<frame name>[:field]" to a log */
static void
log_script(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	GPtrArray *log;
	GString *line;

	log = (GPtrArray *)user_data;
	line = g_string_new(lf_enum_to_nick(LF_TYPE_UI_SCRIPT, (gint)slot));
	g_string_append_printf(line, ":%s", lf_ui_frame_get_name(frame));
	if (args != NULL && lf_hook_event_has_field(args, "event"))
		g_string_append_printf(line, ":%s", lf_hook_event_get_string(args, "event"));
	if (args != NULL && lf_hook_event_has_field(args, "key"))
		g_string_append_printf(line, ":%s", lf_hook_event_get_string(args, "key"));
	if (args != NULL && lf_hook_event_has_field(args, "button"))
		g_string_append_printf(line, ":b%" G_GINT64_FORMAT, lf_hook_event_get_int(args, "button", -1));
	g_ptr_array_add(log, g_string_free(line, FALSE));
}

static void
assert_log(
	GPtrArray   *log,
	const gchar *expected
){
	g_autofree gchar *joined = NULL;

	g_ptr_array_add(log, NULL);
	joined = g_strjoinv(" ", (gchar **)log->pdata);
	g_ptr_array_remove_index(log, log->len - 1);
	g_assert_cmpstr(joined, ==, expected);
	g_ptr_array_set_size(log, 0);
}

/* ------------------------------------------------------------------ */
/* texture sources                                                      */
/* ------------------------------------------------------------------ */

static void
test_source_parse(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfUiTextureSource) a = NULL;
	g_autoptr(LfUiTextureSource) b = NULL;
	g_autoptr(LfUiTextureSource) c = NULL;
	g_autoptr(LfUiTextureSource) d = NULL;
	g_autoptr(LfUiTextureSource) e = NULL;
	g_autoptr(LfUiTextureSource) f = NULL;
	g_autoptr(LfUiTextureSource) g = NULL;
	g_autoptr(LfUiTextureSource) copy = NULL;
	g_autofree gchar *key = NULL;

	a = lf_ui_texture_source_parse("classic:compass.img#64,0,64,14", &error);
	g_assert_no_error(error);
	g_assert_cmpint(a->kind, ==, LF_UI_TEXTURE_SOURCE_CLASSIC);
	g_assert_cmpstr(a->file, ==, "COMPASS.IMG");
	g_assert_true(a->has_rect);
	g_assert_cmpint(a->x, ==, 64);
	g_assert_cmpint(a->y, ==, 0);
	g_assert_cmpint(a->width, ==, 64);
	g_assert_cmpint(a->height, ==, 14);
	g_assert_cmpint(a->alpha_index, ==, LF_TRANSPARENT_INDEX);
	key = lf_ui_texture_source_get_key(a);
	g_assert_cmpstr(key, ==, "classic:COMPASS.IMG");
	g_clear_pointer(&key, g_free);

	/* another transparent palette index (DFU's alternateAlphaIndex) */
	f = lf_ui_texture_source_parse("classic:info01i0.img?alpha=12#0,0,4,4", &error);
	g_assert_no_error(error);
	g_assert_cmpstr(f->file, ==, "INFO01I0.IMG");
	g_assert_cmpint(f->alpha_index, ==, 12);
	g_assert_true(f->has_rect);
	g_assert_cmpint(f->width, ==, 4);
	key = lf_ui_texture_source_get_key(f);
	g_assert_cmpstr(key, ==, "classic:INFO01I0.IMG?alpha=12");
	g_clear_pointer(&key, g_free);
	g = lf_ui_texture_source_parse("cif:test.cif/1?alpha=0", &error);
	g_assert_no_error(error);
	g_assert_cmpint(g->alpha_index, ==, 0);
	key = lf_ui_texture_source_get_key(g);
	g_assert_cmpstr(key, ==, "cif:TEST.CIF/1/0");
	g_clear_pointer(&key, g_free);
	g_clear_pointer(&g, lf_ui_texture_source_free);
	g = lf_ui_texture_source_parse("cif:test.cif/1/2?alpha=255", &error);
	g_assert_no_error(error);
	key = lf_ui_texture_source_get_key(g);
	g_assert_cmpstr(key, ==, "cif:TEST.CIF/1/2?alpha=255");
	g_clear_pointer(&key, g_free);

	b = lf_ui_texture_source_parse("cif:WEAPON04.CIF/3/2", &error);
	g_assert_no_error(error);
	g_assert_cmpint(b->kind, ==, LF_UI_TEXTURE_SOURCE_CIF);
	g_assert_cmpuint(b->record, ==, 3);
	g_assert_cmpuint(b->frame, ==, 2);
	g_assert_false(b->has_rect);

	c = lf_ui_texture_source_parse("CIF:faces.rci/7", &error);
	g_assert_no_error(error);
	g_assert_cmpstr(c->file, ==, "FACES.RCI");
	g_assert_cmpuint(c->frame, ==, 0);
	key = lf_ui_texture_source_get_key(c);
	g_assert_cmpstr(key, ==, "cif:FACES.RCI/7/0");
	g_clear_pointer(&key, g_free);

	d = lf_ui_texture_source_parse("texture:210/3/1#1,1,2,2", &error);
	g_assert_no_error(error);
	g_assert_cmpint(d->kind, ==, LF_UI_TEXTURE_SOURCE_TEXTURE);
	g_assert_cmpuint(d->archive, ==, 210);
	g_assert_cmpuint(d->record, ==, 3);
	g_assert_cmpuint(d->frame, ==, 1);
	key = lf_ui_texture_source_get_key(d);
	g_assert_cmpstr(key, ==, "texture:210/3/1");
	g_clear_pointer(&key, g_free);

	e = lf_ui_texture_source_parse("mod:my-mod/icons/Compass.png", &error);
	g_assert_no_error(error);
	g_assert_cmpint(e->kind, ==, LF_UI_TEXTURE_SOURCE_MOD);
	g_assert_cmpstr(e->mod_id, ==, "my-mod");
	g_assert_cmpstr(e->file, ==, "icons/Compass.png");
	key = lf_ui_texture_source_get_key(e);
	g_assert_cmpstr(key, ==, "mod:my-mod/icons/Compass.png");

	copy = lf_ui_texture_source_copy(e);
	g_assert_cmpstr(copy->file, ==, e->file);
	g_assert_true(copy->file != e->file);
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_UI_TEXTURE_SOURCE_KIND, LF_UI_TEXTURE_SOURCE_MOD),
	                ==, "mod");
}

static void
test_source_errors(void)
{
	static const gchar *const bad[] = {
		"COMPASS.IMG",                    /* no prefix */
		"picture:COMPASS.IMG",            /* unknown kind */
		"classic:",                       /* empty */
		"classic:COMPASS.CIF",            /* wrong extension */
		"classic:dir/COMPASS.IMG",        /* a path */
		"classic:COMPASS.IMG#1,2,3",      /* three numbers */
		"classic:COMPASS.IMG#1,2,0,4",    /* empty rectangle */
		"classic:COMPASS.IMG#-1,2,3,4",   /* negative origin */
		"classic:COMPASS.IMG#a,2,3,4",    /* not a number */
		"cif:WEAPON04.CIF",               /* no record */
		"cif:WEAPON04.IMG/1/0",           /* wrong extension */
		"cif:WEAPON04.CIF/1/0/2",         /* too many parts */
		"texture:512/0/0",                /* archive out of range */
		"texture:210",                    /* no record */
		"mod:only-id",                    /* no path */
		"mod:id/../secret.png",           /* escapes the overlay */
		"mod:id//x.png",                  /* empty component */
		"mod:id\\x.png",                  /* backslash */
		"classic:COMPASS.IMG?alpha=256",  /* not a palette index */
		"classic:COMPASS.IMG?alpha=",     /* no index */
		"classic:COMPASS.IMG?alpha=-1",   /* negative */
		"classic:COMPASS.IMG?beta=1",     /* unknown option */
		"texture:210/3/1?alpha=12",       /* not palette indexed here */
		"mod:id/x.png?alpha=12"           /* not palette indexed */
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(bad); i++) {
		g_autoptr(GError) error = NULL;
		g_autoptr(LfUiTextureSource) source = NULL;

		source = lf_ui_texture_source_parse(bad[i], &error);
		if (source != NULL)
			g_error("'%s' parsed", bad[i]);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
}

/* ------------------------------------------------------------------ */
/* manager: creation and destruction                                    */
/* ------------------------------------------------------------------ */

typedef struct {
	guint  count;
	gchar *type;
	gchar *name;
	gchar *owner;
	gpointer subject;
} Created;

static gboolean
on_created(
	LfHookEvent *event,
	gpointer     user_data
){
	Created *c;

	c = (Created *)user_data;
	c->count++;
	g_free(c->type);
	g_free(c->name);
	g_free(c->owner);
	c->type = g_strdup(lf_hook_event_get_string(event, "type"));
	c->name = g_strdup(lf_hook_event_get_string(event, "name"));
	c->owner = g_strdup(lf_hook_event_get_string(event, "owner"));
	c->subject = lf_hook_event_get_subject(event);
	return FALSE;
}

/* OnLoad set by a ui-frame-created handler runs during creation */
static gboolean
attach_on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	lf_ui_frame_set_script(LF_UI_FRAME(lf_hook_event_get_subject(event)),
	                       LF_UI_SCRIPT_ON_LOAD, log_script, user_data, NULL);
	return FALSE;
}

static void
test_manager_create(
	Ui            *u,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) log = g_ptr_array_new_with_free_func(g_free);
	Created c;
	LfUiFrame *root;
	LfUiFrame *frame;
	LfUiFrame *texture;
	guint id;

	(void)data;
	memset(&c, 0, sizeof(c));

	/* the root */
	root = lf_ui_manager_get_root(u->ui);
	g_assert_nonnull(root);
	g_assert_cmpstr(lf_ui_frame_get_name(root), ==, LF_UI_ROOT_NAME);
	g_assert_true(lf_ui_manager_get_frame(u->ui, LF_UI_ROOT_NAME) == root);
	g_assert_null(lf_ui_frame_get_parent(root));
	g_assert_cmpuint(lf_ui_manager_get_frame_count(u->ui), ==, 1);
	g_assert_true(lf_ui_frame_is_visible(root));
	g_assert_true(lf_ui_manager_get_config(u->ui) == u->config);
	g_assert_true(lf_ui_manager_get_hooks(u->ui) == u->hooks);

	/* creation announces itself */
	id = lf_hook_bus_connect(u->hooks, LF_HOOK_UI_FRAME_CREATED, on_created, &c, NULL, 0);
	lf_hook_bus_connect(u->hooks, LF_HOOK_UI_FRAME_CREATED, attach_on_load, log, NULL, 10);
	frame = lf_ui_manager_create_frame(u->ui, "Frame", "MyFrame", NULL, "my-mod", &error);
	g_assert_no_error(error);
	g_assert_true(LF_IS_UI_FRAME(frame));
	g_assert_cmpuint(c.count, ==, 1);
	g_assert_cmpstr(c.type, ==, "Frame");
	g_assert_cmpstr(c.name, ==, "MyFrame");
	g_assert_cmpstr(c.owner, ==, "my-mod");
	g_assert_true(c.subject == frame);
	assert_log(log, "on-load:MyFrame");
	g_assert_true(lf_ui_frame_get_parent(frame) == root);
	g_assert_true(lf_ui_frame_get_manager(frame) == u->ui);
	g_assert_cmpstr(lf_ui_frame_get_owner(frame), ==, "my-mod");
	g_assert_cmpstr(lf_ui_frame_get_type_name(frame), ==, "Frame");
	g_assert_cmpuint(lf_ui_frame_get_child_count(root), ==, 1);
	g_assert_true(lf_ui_frame_get_child(root, 0) == frame);
	g_assert_null(lf_ui_frame_get_child(root, 1));

	/* each widget type, anonymous, under a parent */
	texture = lf_ui_manager_create_frame(u->ui, "Texture", NULL, frame, NULL, &error);
	g_assert_no_error(error);
	g_assert_true(LF_IS_UI_TEXTURE(texture));
	g_assert_null(lf_ui_frame_get_name(texture));
	g_assert_null(c.name);
	g_assert_null(c.owner);
	g_assert_true(LF_IS_UI_FONT_STRING(make_frame(u->ui, "FontString", NULL, frame)));
	frame = make_frame(u->ui, "Button", "MyButton", frame);
	g_assert_true(LF_IS_UI_BUTTON(frame));
	g_assert_true(lf_ui_frame_get_mouse_enabled(frame));
	g_assert_cmpstr(lf_ui_frame_get_type_name(frame), ==, "Button");
	g_assert_cmpuint(lf_ui_manager_get_frame_count(u->ui), ==, 5);
	g_assert_cmpuint(c.count, ==, 4);
	g_ptr_array_set_size(log, 0);
	lf_hook_bus_disconnect(u->hooks, id);

	/* errors */
	g_assert_null(lf_ui_manager_create_frame(u->ui, "Slider", NULL, NULL, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_null(lf_ui_manager_create_frame(u->ui, "Frame", "MyFrame", NULL, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);
	g_assert_null(lf_ui_manager_create_frame(u->ui, "Frame", LF_UI_ROOT_NAME, NULL, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);
	g_assert_cmpuint(lf_ui_manager_get_frame_count(u->ui), ==, 5);

	g_free(c.type);
	g_free(c.name);
	g_free(c.owner);
}

static void
test_manager_destroy(
	Ui            *u,
	gconstpointer  data
){
	LfUiFrame *a;
	LfUiFrame *a_child;
	LfUiFrame *b;
	LfUiFrame *b_child;
	LfUiFrame *keep;
	g_autoptr(LfUiFrame) held = NULL;
	g_autoptr(GError) error = NULL;

	(void)data;
	a = lf_ui_manager_create_frame(u->ui, "Frame", "A", NULL, "mod-a", &error);
	a_child = lf_ui_manager_create_frame(u->ui, "Texture", "AChild", a, "mod-a", &error);
	b = lf_ui_manager_create_frame(u->ui, "Frame", "B", NULL, "mod-b", &error);
	b_child = lf_ui_manager_create_frame(u->ui, "Frame", "BChild", b, "mod-a", &error);
	keep = make_frame(u->ui, "Frame", "Keep", NULL);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_ui_manager_get_frame_count(u->ui), ==, 6);

	/* anchors into a destroyed subtree are dropped */
	lf_ui_frame_set_point(keep, LF_UI_POINT_TOP_LEFT, a_child, LF_UI_POINT_BOTTOM_LEFT, 0, 0);
	lf_ui_frame_set_point(keep, LF_UI_POINT_BOTTOM_RIGHT, NULL, LF_UI_POINT_BOTTOM_RIGHT, 0, 0);
	g_assert_cmpuint(lf_ui_frame_get_point_count(keep), ==, 2);

	/* a held reference survives destruction as a dead frame */
	held = (LfUiFrame *)g_object_ref(a_child);
	lf_ui_frame_register_event(a_child, "SOME_EVENT");

	/* owner: A with its child, then B's child; B stays */
	g_assert_cmpuint(lf_ui_manager_destroy_owner(u->ui, "mod-a"), ==, 3);
	g_assert_cmpuint(lf_ui_manager_get_frame_count(u->ui), ==, 3);
	g_assert_null(lf_ui_manager_get_frame(u->ui, "A"));
	g_assert_null(lf_ui_manager_get_frame(u->ui, "AChild"));
	g_assert_null(lf_ui_manager_get_frame(u->ui, "BChild"));
	g_assert_true(lf_ui_manager_get_frame(u->ui, "B") == b);
	g_assert_cmpuint(lf_ui_frame_get_child_count(b), ==, 0);
	g_assert_cmpuint(lf_ui_frame_get_point_count(keep), ==, 1);
	g_assert_null(lf_ui_frame_get_manager(held));
	g_assert_false(lf_ui_frame_is_visible(held));
	g_assert_false(lf_ui_frame_is_event_registered(held, "SOME_EVENT"));
	g_assert_cmpuint(lf_ui_manager_fire_event(u->ui, "SOME_EVENT", NULL), ==, 0);
	(void)b_child;

	/* names are free again */
	a = lf_ui_manager_create_frame(u->ui, "Frame", "A", NULL, NULL, &error);
	g_assert_no_error(error);
	g_assert_nonnull(a);

	/* destroy_frame takes the subtree */
	make_frame(u->ui, "Frame", "BNew", b);
	lf_ui_manager_destroy_frame(u->ui, b);
	g_assert_null(lf_ui_manager_get_frame(u->ui, "B"));
	g_assert_null(lf_ui_manager_get_frame(u->ui, "BNew"));
	g_assert_cmpuint(lf_ui_manager_get_frame_count(u->ui), ==, 3);
	g_assert_cmpuint(lf_ui_manager_destroy_owner(u->ui, "nobody"), ==, 0);
}

static void
test_manager_reparent(
	Ui            *u,
	gconstpointer  data
){
	LfUiFrame *a;
	LfUiFrame *b;
	LfUiFrame *c;
	LfUiFrame *root;

	(void)data;
	root = lf_ui_manager_get_root(u->ui);
	a = make_frame(u->ui, "Frame", "A", NULL);
	b = make_frame(u->ui, "Frame", "B", a);
	c = make_frame(u->ui, "Frame", "C", NULL);

	lf_ui_frame_set_parent(c, b);
	g_assert_true(lf_ui_frame_get_parent(c) == b);
	g_assert_cmpuint(lf_ui_frame_get_child_count(root), ==, 1);
	lf_ui_frame_set_parent(c, NULL);
	g_assert_true(lf_ui_frame_get_parent(c) == root);

	/* cycles and the root are refused */
	g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "*own ancestor*");
	lf_ui_frame_set_parent(a, b);
	g_test_assert_expected_messages();
	g_assert_true(lf_ui_frame_get_parent(a) == root);
	g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "*cannot be re-parented*");
	lf_ui_frame_set_parent(root, a);
	g_test_assert_expected_messages();
}

/* ------------------------------------------------------------------ */
/* layout                                                               */
/* ------------------------------------------------------------------ */

static void
test_layout_anchors(
	Ui            *u,
	gconstpointer  data
){
	LfUiFrame *box;
	LfUiFrame *br;
	LfUiFrame *center;
	LfUiFrame *below;
	LfUiFrame *implicit;
	LfUiFrame *right_of;
	LfUiFrame *relative;
	LfUiPoint point;
	LfUiPoint rpoint;
	gfloat x;
	gfloat y;
	gfloat w;
	gfloat h;

	(void)data;

	/* without a skin: 320x200 at the largest whole factor */
	lf_ui_manager_layout(u->ui, 1280, 720);
	lf_ui_manager_get_canvas_size(u->ui, &w, &h);
	g_assert_cmpfloat(w, ==, 320.0f);
	g_assert_cmpfloat(h, ==, 200.0f);
	g_assert_cmpfloat(lf_ui_manager_get_canvas_scale(u->ui), ==, 3.0f);
	assert_rect(lf_ui_manager_get_root(u->ui), 0, 0, 320, 200);

	/* top-left with an offset (y grows downwards) */
	box = make_frame(u->ui, "Frame", "Box", NULL);
	lf_ui_frame_set_size(box, 100, 50);
	lf_ui_frame_set_point(box, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 10, 20);
	g_assert_cmpuint(lf_ui_frame_get_point_count(box), ==, 1);
	g_assert_true(lf_ui_frame_get_point(box, 0, &point, &relative, &rpoint, &x, &y));
	g_assert_cmpint(point, ==, LF_UI_POINT_TOP_LEFT);
	g_assert_null(relative);
	g_assert_cmpint(rpoint, ==, LF_UI_POINT_TOP_LEFT);
	g_assert_cmpfloat(x, ==, 10.0f);
	g_assert_cmpfloat(y, ==, 20.0f);
	g_assert_false(lf_ui_frame_get_point(box, 1, NULL, NULL, NULL, NULL, NULL));
	lf_ui_frame_get_size(box, &w, &h);
	g_assert_cmpfloat(w, ==, 100.0f);
	g_assert_cmpfloat(h, ==, 50.0f);

	/* bottom-right corner of the canvas (negative offsets move inside) */
	br = make_frame(u->ui, "Frame", "BR", NULL);
	lf_ui_frame_set_size(br, 69, 17);
	lf_ui_frame_set_point(br, LF_UI_POINT_BOTTOM_RIGHT, NULL, LF_UI_POINT_BOTTOM_RIGHT, -1, -2);

	/* centred inside the box */
	center = make_frame(u->ui, "Frame", "Center", box);
	lf_ui_frame_set_size(center, 10, 10);
	lf_ui_frame_set_point(center, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0, 0);

	/* below the box, relative to a sibling (top to its bottom) */
	below = make_frame(u->ui, "Frame", "Below", NULL);
	lf_ui_frame_set_size(below, 30, 5);
	lf_ui_frame_set_point(below, LF_UI_POINT_TOP, box, LF_UI_POINT_BOTTOM, 0, 1);

	/* right of the box, vertically centred */
	right_of = make_frame(u->ui, "Frame", "RightOf", NULL);
	lf_ui_frame_set_size(right_of, 4, 4);
	lf_ui_frame_set_point(right_of, LF_UI_POINT_LEFT, box, LF_UI_POINT_RIGHT, 2, 0);

	/* no anchors: the parent's top-left corner */
	implicit = make_frame(u->ui, "Frame", "Implicit", box);
	lf_ui_frame_set_size(implicit, 3, 3);

	lf_ui_manager_layout(u->ui, 320, 200);
	assert_rect(box, 10, 20, 100, 50);
	assert_rect(br, 320 - 1 - 69, 200 - 2 - 17, 69, 17);
	assert_rect(center, 55, 40, 10, 10);
	assert_rect(below, 45, 71, 30, 5);
	assert_rect(right_of, 112, 43, 4, 4);
	assert_rect(implicit, 10, 20, 3, 3);

	/* replacing the anchor of the same point */
	lf_ui_frame_set_point(box, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 0, 0);
	g_assert_cmpuint(lf_ui_frame_get_point_count(box), ==, 1);
	lf_ui_manager_layout(u->ui, 320, 200);
	assert_rect(box, 0, 0, 100, 50);
	assert_rect(below, 35, 51, 30, 5);
}

static void
test_layout_stretch_scale_cycle(
	Ui            *u,
	gconstpointer  data
){
	LfUiFrame *panel;
	LfUiFrame *fill;
	LfUiFrame *bar;
	LfUiFrame *scaled;
	LfUiFrame *a;
	LfUiFrame *b;
	LfUiFrame *after;
	LfUiRect rect;

	(void)data;

	/* two opposite anchors stretch; set_all_points covers */
	panel = make_frame(u->ui, "Frame", "Panel", NULL);
	lf_ui_frame_set_point(panel, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 10, 10);
	lf_ui_frame_set_point(panel, LF_UI_POINT_BOTTOM_RIGHT, NULL, LF_UI_POINT_BOTTOM_RIGHT, -10, -10);
	fill = make_frame(u->ui, "Texture", "Fill", panel);
	lf_ui_frame_set_all_points(fill, NULL);
	g_assert_cmpuint(lf_ui_frame_get_point_count(fill), ==, 2);

	/* a bar stretched horizontally only */
	bar = make_frame(u->ui, "Frame", "Bar", panel);
	lf_ui_frame_set_size(bar, 0, 6);
	lf_ui_frame_set_point(bar, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 0, 0);
	lf_ui_frame_set_point(bar, LF_UI_POINT_TOP_RIGHT, NULL, LF_UI_POINT_TOP_RIGHT, 0, 0);

	/* scale multiplies down the tree and applies to size and offsets
	 * (Fill: 2, Scaled: 1.5, so 3 in all) */
	lf_ui_frame_set_scale(fill, 2.0f);
	scaled = make_frame(u->ui, "Frame", "Scaled", fill);
	lf_ui_frame_set_size(scaled, 10, 5);
	lf_ui_frame_set_point(scaled, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 3, 4);
	lf_ui_frame_set_scale(scaled, 1.5f);
	g_assert_cmpfloat(lf_ui_frame_get_scale(scaled), ==, 1.5f);

	/* a cycle leaves both unresolved; frames anchored to them too */
	a = make_frame(u->ui, "Frame", "CycleA", NULL);
	b = make_frame(u->ui, "Frame", "CycleB", NULL);
	lf_ui_frame_set_point(a, LF_UI_POINT_TOP_LEFT, b, LF_UI_POINT_BOTTOM_LEFT, 0, 0);
	lf_ui_frame_set_point(b, LF_UI_POINT_TOP_LEFT, a, LF_UI_POINT_BOTTOM_LEFT, 0, 0);
	after = make_frame(u->ui, "Frame", "AfterCycle", NULL);
	lf_ui_frame_set_point(after, LF_UI_POINT_TOP_LEFT, a, LF_UI_POINT_TOP_LEFT, 0, 0);

	lf_ui_manager_layout(u->ui, 320, 200);
	assert_rect(panel, 10, 10, 300, 180);
	assert_rect(fill, 10, 10, 300, 180);
	assert_rect(bar, 10, 10, 300, 6);
	assert_rect(scaled, 10 + 3 * 3, 10 + 4 * 3, 30, 15);
	g_assert_false(lf_ui_frame_get_rect(a, &rect));
	g_assert_cmpfloat(rect.width, ==, 0.0f);
	g_assert_false(lf_ui_frame_get_rect(b, &rect));
	g_assert_false(lf_ui_frame_get_rect(after, &rect));

	/* clearing breaks the cycle: back to the parent's corner */
	lf_ui_frame_clear_all_points(a);
	lf_ui_manager_layout(u->ui, 320, 200);
	g_assert_true(lf_ui_frame_get_rect(a, &rect));
	g_assert_true(lf_ui_frame_get_rect(b, &rect));
	g_assert_true(lf_ui_frame_get_rect(after, &rect));
}

static void
test_layout_font_string(
	Ui            *u,
	gconstpointer  data
){
	g_autoptr(TestSkin) skin = NULL;
	LfUiFrame *label;
	gfloat rgba[4];

	(void)data;
	label = make_frame(u->ui, "FontString", "Label", NULL);
	lf_ui_font_string_set_text(LF_UI_FONT_STRING(label), "Hello");
	lf_ui_frame_set_point(label, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0, 4);
	g_assert_cmpstr(lf_ui_font_string_get_text(LF_UI_FONT_STRING(label)), ==, "Hello");
	g_assert_cmpint(lf_ui_font_string_get_justify(LF_UI_FONT_STRING(label)), ==, LF_UI_JUSTIFY_LEFT);
	lf_ui_font_string_set_font(LF_UI_FONT_STRING(label), "FONT0004.FNT");
	g_assert_cmpstr(lf_ui_font_string_get_font(LF_UI_FONT_STRING(label)), ==, "FONT0004.FNT");
	lf_ui_font_string_get_color(LF_UI_FONT_STRING(label), rgba);
	g_assert_cmpfloat(rgba[0], ==, 1.0f);
	lf_ui_font_string_set_color(LF_UI_FONT_STRING(label), 0.5f, 2.0f, 0.0f, 1.0f);
	lf_ui_font_string_get_color(LF_UI_FONT_STRING(label), rgba);
	g_assert_cmpfloat(rgba[0], ==, 0.5f);
	g_assert_cmpfloat(rgba[1], ==, 1.0f);

	/* no skin: nothing to measure, an empty rectangle at the anchor */
	lf_ui_manager_layout(u->ui, 320, 200);
	assert_rect(label, 160, 4, 0, 0);

	/* with a skin the text size is the frame size */
	skin = (TestSkin *)g_object_new(TEST_TYPE_SKIN, NULL);
	lf_ui_manager_set_skin(u->ui, LF_UI_SKIN(skin));
	g_assert_true(lf_ui_manager_get_skin(u->ui) == LF_UI_SKIN(skin));
	lf_ui_manager_layout(u->ui, 320, 200);
	assert_rect(label, 160 - 15, 4, 30, 8);

	/* an explicit size wins */
	lf_ui_frame_set_size(label, 50, 10);
	lf_ui_manager_layout(u->ui, 320, 200);
	assert_rect(label, 135, 4, 50, 10);
	lf_ui_manager_set_skin(u->ui, NULL);
}

/* ------------------------------------------------------------------ */
/* strata, levels and drawing                                           */
/* ------------------------------------------------------------------ */

static LfUiFrame *
make_texture(
	LfUiManager *ui,
	const gchar *name,
	LfUiFrame   *parent
){
	g_autofree gchar *source = NULL;
	LfUiFrame *frame;

	frame = make_frame(ui, "Texture", name, parent);
	source = g_strdup_printf("classic:%s.IMG", name);
	lf_ui_texture_set_source(LF_UI_TEXTURE(frame), source);
	lf_ui_frame_set_all_points(frame, NULL);
	return frame;
}


/*
 * test_level_subtree:
 * Setting a frame's level moves the own levels of its descendants by
 * the same amount: a box raised five above its panel stays above the
 * panel and below a sibling tree raised later (stacked windows).
 */
static void
test_level_subtree(
	Ui            *u,
	gconstpointer  data
){
	LfUiFrame *first;
	LfUiFrame *panel;
	LfUiFrame *box;
	LfUiFrame *box_text;
	LfUiFrame *second;
	LfUiFrame *second_panel;

	(void)data;
	first = make_frame(u->ui, "Frame", "LevelFirst", NULL);
	lf_ui_frame_set_level(first, 10);
	panel = make_frame(u->ui, "Frame", "LevelFirstPanel", first);
	box = make_frame(u->ui, "Frame", "LevelFirstBox", panel);
	lf_ui_frame_set_level(box, lf_ui_frame_get_level(panel) + 5);
	box_text = make_frame(u->ui, "Frame", "LevelFirstText", box);
	g_assert_cmpint(lf_ui_frame_get_level(box), ==, 16);
	g_assert_cmpint(lf_ui_frame_get_level(box_text), ==, 17);

	/* raising the tree keeps the box five above the panel */
	lf_ui_frame_set_level(first, 110);
	g_assert_cmpint(lf_ui_frame_get_level(panel), ==, 111);
	g_assert_cmpint(lf_ui_frame_get_level(box), ==, 116);
	g_assert_cmpint(lf_ui_frame_get_level(box_text), ==, 117);

	/* a tree raised above it draws above the whole first tree */
	second = make_frame(u->ui, "Frame", "LevelSecond", NULL);
	second_panel = make_frame(u->ui, "Frame", "LevelSecondPanel", second);
	lf_ui_frame_set_level(second, 210);
	g_assert_cmpint(lf_ui_frame_get_level(second_panel), >, lf_ui_frame_get_level(box_text));

	/* lowering moves them back down; setting the same level is a no-op */
	lf_ui_frame_set_level(first, 20);
	g_assert_cmpint(lf_ui_frame_get_level(box), ==, 26);
	lf_ui_frame_set_level(first, 20);
	g_assert_cmpint(lf_ui_frame_get_level(box), ==, 26);
}

static void
test_strata_order(
	Ui            *u,
	gconstpointer  data
){
	g_autoptr(TestSkin) skin = NULL;
	g_autoptr(GPtrArray) order = NULL;
	g_autofree gchar *calls = NULL;
	LfUiFrame *dialog;
	LfUiFrame *low;
	LfUiFrame *low_child;
	LfUiFrame *medium_a;
	LfUiFrame *medium_b;
	LfUiFrame *raised;
	LfUiFrame *hidden;
	LfUiFrame *faded;
	LfUiFrame *colored;
	gfloat rgba[4];

	(void)data;
	skin = (TestSkin *)g_object_new(TEST_TYPE_SKIN, NULL);

	/* created out of order on purpose */
	dialog = make_texture(u->ui, "DIALOG", NULL);
	lf_ui_frame_set_strata(dialog, LF_UI_STRATA_DIALOG);
	medium_a = make_texture(u->ui, "MEDA", NULL);
	low = make_texture(u->ui, "LOW", NULL);
	lf_ui_frame_set_strata(low, LF_UI_STRATA_LOW);
	low_child = make_texture(u->ui, "LOWCHILD", low);
	medium_b = make_texture(u->ui, "MEDB", NULL);
	raised = make_texture(u->ui, "RAISED", NULL);
	lf_ui_frame_set_level(raised, 0);
	g_assert_false(lf_ui_texture_get_backdrop(LF_UI_TEXTURE(raised), rgba));
	lf_ui_texture_set_backdrop(LF_UI_TEXTURE(raised), 0.0f, 0.0f, 0.0f, 0.75f);
	g_assert_true(lf_ui_texture_get_backdrop(LF_UI_TEXTURE(raised), rgba));
	g_assert_cmpfloat(rgba[3], ==, 0.75f);
	hidden = make_texture(u->ui, "HIDDEN", NULL);
	lf_ui_frame_hide(hidden);
	faded = make_texture(u->ui, "FADED", NULL);
	lf_ui_frame_set_alpha(faded, 0.0f);
	colored = make_frame(u->ui, "Texture", "Colored", low);
	lf_ui_frame_set_all_points(colored, NULL);
	lf_ui_texture_set_color(LF_UI_TEXTURE(colored), 1, 0, 0, 1);
	g_assert_true(lf_ui_texture_get_color(LF_UI_TEXTURE(colored), rgba));
	g_assert_null(lf_ui_texture_get_source(LF_UI_TEXTURE(colored)));

	/* inheritance: the child takes LOW and level + 1 */
	g_assert_cmpint(lf_ui_frame_get_strata(low_child), ==, LF_UI_STRATA_LOW);
	g_assert_cmpint(lf_ui_frame_get_level(low), ==, 1);
	g_assert_cmpint(lf_ui_frame_get_level(low_child), ==, 2);
	g_assert_cmpint(lf_ui_frame_get_strata(medium_a), ==, LF_UI_STRATA_MEDIUM);
	g_assert_cmpint(lf_ui_frame_get_strata(lf_ui_manager_get_root(u->ui)), ==,
	                LF_UI_STRATA_BACKGROUND);

	/* order: root, LOW (level 1, 2), MEDIUM (level 0 before 1, creation), DIALOG */
	order = lf_ui_manager_get_draw_order(u->ui);
	g_assert_cmpuint(order->len, ==, 9);
	g_assert_true(g_ptr_array_index(order, 0) == lf_ui_manager_get_root(u->ui));
	g_assert_true(g_ptr_array_index(order, 1) == low);
	g_assert_true(g_ptr_array_index(order, 2) == low_child);
	g_assert_true(g_ptr_array_index(order, 3) == colored);
	g_assert_true(g_ptr_array_index(order, 4) == raised);
	g_assert_true(g_ptr_array_index(order, 5) == medium_a);
	g_assert_true(g_ptr_array_index(order, 6) == medium_b);
	g_assert_true(g_ptr_array_index(order, 7) == faded);
	g_assert_true(g_ptr_array_index(order, 8) == dialog);

	/* drawing walks that order; hidden and fully transparent frames draw nothing */
	lf_ui_manager_draw(u->ui, 640, 400);    /* no skin: nothing */
	lf_ui_manager_set_skin(u->ui, LF_UI_SKIN(skin));
	lf_ui_manager_draw(u->ui, 640, 400);
	g_assert_cmpuint(skin->begins, ==, 1);
	g_assert_cmpuint(skin->ends, ==, 1);
	g_ptr_array_add(skin->calls, NULL);
	calls = g_strjoinv("|", (gchar **)skin->calls->pdata);
	g_assert_cmpstr(calls, ==,
		"texture classic:LOW.IMG|texture classic:LOWCHILD.IMG|fill|"
		"fill|texture classic:RAISED.IMG|texture classic:MEDA.IMG|texture classic:MEDB.IMG|"
		"texture classic:DIALOG.IMG");

	/* the topmost mouse-enabled frame wins hit tests */
	lf_ui_manager_layout(u->ui, 320, 200);
	g_assert_null(lf_ui_manager_get_frame_at(u->ui, 5, 5));
	lf_ui_frame_set_mouse_enabled(low, TRUE);
	lf_ui_frame_set_mouse_enabled(medium_b, TRUE);
	g_assert_true(lf_ui_manager_get_frame_at(u->ui, 5, 5) == medium_b);
	lf_ui_frame_set_mouse_enabled(dialog, TRUE);
	g_assert_true(lf_ui_manager_get_frame_at(u->ui, 5, 5) == dialog);
	lf_ui_frame_hide(dialog);
	g_assert_true(lf_ui_manager_get_frame_at(u->ui, 5, 5) == medium_b);
	g_assert_null(lf_ui_manager_get_frame_at(u->ui, 500, 5));
	lf_ui_manager_set_skin(u->ui, NULL);
}

/* ------------------------------------------------------------------ */
/* events, visibility, updates                                          */
/* ------------------------------------------------------------------ */

typedef struct {
	guint  count;
	gchar *event;
	gint64 value;
} UiEventSeen;

static gboolean
on_ui_event(
	LfHookEvent *event,
	gpointer     user_data
){
	UiEventSeen *seen;

	seen = (UiEventSeen *)user_data;
	seen->count++;
	g_free(seen->event);
	seen->event = g_strdup(lf_hook_event_get_string(event, "event"));
	seen->value = lf_hook_event_get_int(event, "value", -1);
	return FALSE;
}

/* an OnEvent handler that checks the copied argument */
static void
check_value_script(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	(void)slot;
	g_assert_cmpint(lf_hook_event_get_int(args, "value", -1), ==, 42);
	g_assert_true(lf_hook_event_get_object(args, "thing") == user_data);
	(void)frame;
}

static void
test_events(
	Ui            *u,
	gconstpointer  data
){
	g_autoptr(GPtrArray) log = g_ptr_array_new_with_free_func(g_free);
	g_autoptr(LfHookEvent) args = NULL;
	g_autoptr(GObject) thing = NULL;
	UiEventSeen seen;
	LfUiFrame *a;
	LfUiFrame *b;
	LfUiFrame *c;

	(void)data;
	memset(&seen, 0, sizeof(seen));
	lf_hook_bus_connect(u->hooks, LF_HOOK_UI_EVENT, on_ui_event, &seen, NULL, 0);

	a = make_frame(u->ui, "Frame", "A", NULL);
	b = make_frame(u->ui, "Frame", "B", NULL);
	c = make_frame(u->ui, "Frame", "C", NULL);
	lf_ui_frame_set_script(a, LF_UI_SCRIPT_ON_EVENT, log_script, log, NULL);
	lf_ui_frame_set_script(b, LF_UI_SCRIPT_ON_EVENT, log_script, log, NULL);
	lf_ui_frame_set_script(c, LF_UI_SCRIPT_ON_EVENT, log_script, log, NULL);
	g_assert_true(lf_ui_frame_has_script(a, LF_UI_SCRIPT_ON_EVENT));
	g_assert_false(lf_ui_frame_has_script(a, LF_UI_SCRIPT_ON_CLICK));

	/* registration order, hidden frames included */
	lf_ui_frame_register_event(c, "PLAYER_MESSAGE");
	lf_ui_frame_register_event(a, "PLAYER_MESSAGE");
	lf_ui_frame_register_event(a, "PLAYER_MESSAGE");   /* once */
	lf_ui_frame_register_event(b, "SPACE_CHANGED");
	lf_ui_frame_hide(a);
	g_assert_true(lf_ui_frame_is_event_registered(a, "PLAYER_MESSAGE"));
	g_assert_false(lf_ui_frame_is_event_registered(b, "PLAYER_MESSAGE"));

	args = lf_hook_event_new(LF_HOOK_STARTUP);
	lf_hook_event_set_int(args, "value", 7);
	g_assert_cmpuint(lf_ui_manager_fire_event(u->ui, "PLAYER_MESSAGE", args), ==, 2);
	assert_log(log, "on-event:C:PLAYER_MESSAGE on-event:A:PLAYER_MESSAGE");
	g_assert_cmpuint(seen.count, ==, 1);
	g_assert_cmpstr(seen.event, ==, "PLAYER_MESSAGE");
	g_assert_cmpint(seen.value, ==, 7);

	/* nobody registered: the hook still fires */
	g_assert_cmpuint(lf_ui_manager_fire_event(u->ui, "NOBODY", NULL), ==, 0);
	g_assert_cmpuint(seen.count, ==, 2);
	g_assert_cmpint(seen.value, ==, -1);

	/* unregistering */
	g_assert_true(lf_ui_frame_unregister_event(c, "PLAYER_MESSAGE"));
	g_assert_false(lf_ui_frame_unregister_event(c, "PLAYER_MESSAGE"));
	g_assert_cmpuint(lf_ui_manager_fire_event(u->ui, "PLAYER_MESSAGE", NULL), ==, 1);
	assert_log(log, "on-event:A:PLAYER_MESSAGE");
	lf_ui_frame_register_event(a, "SPACE_CHANGED");
	lf_ui_frame_unregister_all_events(a);
	g_assert_cmpuint(lf_ui_manager_fire_event(u->ui, "PLAYER_MESSAGE", NULL), ==, 0);
	g_assert_cmpuint(lf_ui_manager_fire_event(u->ui, "SPACE_CHANGED", NULL), ==, 1);
	assert_log(log, "on-event:B:SPACE_CHANGED");

	/* object fields are copied into the bag */
	thing = (GObject *)g_object_new(G_TYPE_OBJECT, NULL);
	lf_hook_event_set_int(args, "value", 42);
	lf_hook_event_set_object(args, "thing", thing);
	lf_ui_frame_set_script(b, LF_UI_SCRIPT_ON_EVENT, check_value_script, thing, NULL);
	g_assert_cmpuint(lf_ui_manager_fire_event(u->ui, "SPACE_CHANGED", args), ==, 1);

	/* engine hooks become UI events */
	lf_ui_frame_set_script(b, LF_UI_SCRIPT_ON_EVENT, log_script, log, NULL);
	lf_ui_frame_register_event(b, "PLAYER_ENTERING_WORLD");
	lf_hook_bus_emit_simple(u->hooks, LF_HOOK_WORLD_READY);
	lf_hook_bus_emit_simple(u->hooks, LF_HOOK_SPACE_CHANGED);
	assert_log(log, "on-event:B:PLAYER_ENTERING_WORLD on-event:B:SPACE_CHANGED");
	g_free(seen.event);
}

/* data released by script replacement */
static void
count_destroy(gpointer data)
{
	(*(guint *)data)++;
}

static void
noop_script(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	(void)frame;
	(void)slot;
	(void)args;
	(void)user_data;
}

static void
test_visibility_and_scripts(
	Ui            *u,
	gconstpointer  data
){
	g_autoptr(GPtrArray) log = g_ptr_array_new_with_free_func(g_free);
	LfUiFrame *parent;
	LfUiFrame *child;
	LfUiFrame *hidden_child;
	guint destroyed;

	(void)data;
	parent = make_frame(u->ui, "Frame", "Parent", NULL);
	child = make_frame(u->ui, "Frame", "Child", parent);
	hidden_child = make_frame(u->ui, "Frame", "HiddenChild", parent);
	lf_ui_frame_hide(hidden_child);
	lf_ui_frame_set_script(parent, LF_UI_SCRIPT_ON_SHOW, log_script, log, NULL);
	lf_ui_frame_set_script(parent, LF_UI_SCRIPT_ON_HIDE, log_script, log, NULL);
	lf_ui_frame_set_script(child, LF_UI_SCRIPT_ON_SHOW, log_script, log, NULL);
	lf_ui_frame_set_script(child, LF_UI_SCRIPT_ON_HIDE, log_script, log, NULL);
	lf_ui_frame_set_script(hidden_child, LF_UI_SCRIPT_ON_SHOW, log_script, log, NULL);
	lf_ui_frame_set_script(child, LF_UI_SCRIPT_ON_UPDATE, log_script, log, NULL);

	/* frames start shown */
	g_assert_true(lf_ui_frame_is_shown(child));
	g_assert_true(lf_ui_frame_is_visible(child));

	/* hiding the parent hides the subtree; scripts run where visibility changed */
	lf_ui_frame_hide(parent);
	assert_log(log, "on-hide:Parent on-hide:Child");
	g_assert_true(lf_ui_frame_is_shown(child));
	g_assert_false(lf_ui_frame_is_visible(child));
	lf_ui_frame_hide(parent);
	assert_log(log, "");

	/* OnUpdate only for visible frames */
	lf_ui_manager_update(u->ui, 0.5);
	assert_log(log, "");

	lf_ui_frame_hide(child);
	lf_ui_frame_show(parent);
	assert_log(log, "on-show:Parent");
	lf_ui_frame_show(child);
	assert_log(log, "on-show:Child");
	lf_ui_manager_update(u->ui, 0.5);
	assert_log(log, "on-update:Child");

	/* alpha multiplies, scripts can be cleared, data is released */
	lf_ui_frame_set_alpha(parent, 0.5f);
	lf_ui_frame_set_alpha(child, 3.0f);
	g_assert_cmpfloat(lf_ui_frame_get_alpha(child), ==, 1.0f);
	g_assert_cmpfloat(lf_ui_frame_get_alpha(parent), ==, 0.5f);
	destroyed = 0;
	lf_ui_frame_set_script(child, LF_UI_SCRIPT_ON_VALUE_CHANGED, noop_script, &destroyed, count_destroy);
	g_assert_true(lf_ui_frame_run_script(child, LF_UI_SCRIPT_ON_VALUE_CHANGED, NULL));
	lf_ui_frame_set_script(child, LF_UI_SCRIPT_ON_VALUE_CHANGED, NULL, NULL, NULL);
	g_assert_cmpuint(destroyed, ==, 1);
	g_assert_false(lf_ui_frame_run_script(child, LF_UI_SCRIPT_ON_VALUE_CHANGED, NULL));
	lf_ui_frame_set_script(child, LF_UI_SCRIPT_ON_VALUE_CHANGED, noop_script, &destroyed, count_destroy);
	lf_ui_manager_destroy_frame(u->ui, child);
	g_assert_cmpuint(destroyed, ==, 2);
}

/* ------------------------------------------------------------------ */
/* input                                                                */
/* ------------------------------------------------------------------ */

static void
test_input_pointer(
	Ui            *u,
	gconstpointer  data
){
	g_autoptr(GPtrArray) log = g_ptr_array_new_with_free_func(g_free);
	g_autoptr(TestSkin) skin = NULL;
	g_autofree gchar *calls = NULL;
	LfUiFrame *panel;
	LfUiFrame *button;
	LfUiFrame *drag;

	(void)data;
	skin = (TestSkin *)g_object_new(TEST_TYPE_SKIN, NULL);

	/* a 100x100 panel with a 20x10 button inside, at scale 2 */
	panel = make_frame(u->ui, "Frame", "Panel", NULL);
	lf_ui_frame_set_size(panel, 100, 100);
	lf_ui_frame_set_point(panel, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 0, 0);
	lf_ui_frame_set_mouse_enabled(panel, TRUE);
	button = make_frame(u->ui, "Button", "Button", panel);
	lf_ui_frame_set_size(button, 20, 10);
	lf_ui_frame_set_point(button, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 10, 10);
	lf_ui_button_set_normal_texture(LF_UI_BUTTON(button), "classic:NORMAL.IMG");
	lf_ui_button_set_pushed_texture(LF_UI_BUTTON(button), "classic:PUSHED.IMG");
	lf_ui_button_set_highlight_texture(LF_UI_BUTTON(button), "classic:HIGH.IMG");
	lf_ui_button_set_disabled_texture(LF_UI_BUTTON(button), "classic:OFF.IMG");
	drag = make_frame(u->ui, "Frame", "Drag", NULL);
	lf_ui_frame_set_size(drag, 10, 10);
	lf_ui_frame_set_point(drag, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 200, 100);
	lf_ui_frame_set_mouse_enabled(drag, TRUE);
	lf_ui_manager_layout(u->ui, 640, 400);
	g_assert_cmpfloat(lf_ui_manager_get_canvas_scale(u->ui), ==, 2.0f);

	lf_ui_frame_set_script(panel, LF_UI_SCRIPT_ON_ENTER, log_script, log, NULL);
	lf_ui_frame_set_script(panel, LF_UI_SCRIPT_ON_LEAVE, log_script, log, NULL);
	lf_ui_frame_set_script(button, LF_UI_SCRIPT_ON_ENTER, log_script, log, NULL);
	lf_ui_frame_set_script(button, LF_UI_SCRIPT_ON_LEAVE, log_script, log, NULL);
	lf_ui_frame_set_script(button, LF_UI_SCRIPT_ON_CLICK, log_script, log, NULL);
	lf_ui_frame_set_script(panel, LF_UI_SCRIPT_ON_CLICK, log_script, log, NULL);
	lf_ui_frame_set_script(drag, LF_UI_SCRIPT_ON_DRAG_START, log_script, log, NULL);
	lf_ui_frame_set_script(drag, LF_UI_SCRIPT_ON_DRAG_STOP, log_script, log, NULL);
	lf_ui_frame_set_script(drag, LF_UI_SCRIPT_ON_CLICK, log_script, log, NULL);

	/* hover (screen pixels / 2) */
	g_assert_true(lf_ui_manager_pointer_move(u->ui, 10, 10));
	assert_log(log, "on-enter:Panel");
	g_assert_true(lf_ui_manager_pointer_move(u->ui, 30, 30));
	assert_log(log, "on-leave:Panel on-enter:Button");
	g_assert_false(lf_ui_manager_pointer_move(u->ui, 600, 390));
	assert_log(log, "on-leave:Button");

	/* a click on the button; the highlight shows while hovering */
	lf_ui_manager_pointer_move(u->ui, 30, 30);
	g_ptr_array_set_size(log, 0);
	g_assert_true(lf_ui_manager_pointer_button(u->ui, 0, TRUE, 30, 30));
	g_assert_true(lf_ui_button_is_pressed(LF_UI_BUTTON(button)));
	lf_ui_manager_set_skin(u->ui, LF_UI_SKIN(skin));
	lf_ui_manager_draw(u->ui, 640, 400);
	g_ptr_array_add(skin->calls, NULL);
	calls = g_strjoinv("|", (gchar **)skin->calls->pdata);
	g_assert_cmpstr(calls, ==, "texture classic:PUSHED.IMG|texture classic:HIGH.IMG");
	g_ptr_array_set_size(skin->calls, 0);
	g_assert_true(lf_ui_manager_pointer_button(u->ui, 0, FALSE, 30, 30));
	g_assert_false(lf_ui_button_is_pressed(LF_UI_BUTTON(button)));
	assert_log(log, "on-click:Button:b0");

	/* released elsewhere: no click; on a plain frame: OnClick */
	lf_ui_manager_pointer_button(u->ui, 0, TRUE, 30, 30);
	lf_ui_manager_pointer_button(u->ui, 0, FALSE, 150, 150);
	assert_log(log, "");
	lf_ui_manager_pointer_button(u->ui, 1, TRUE, 150, 150);
	lf_ui_manager_pointer_button(u->ui, 1, FALSE, 150, 150);
	assert_log(log, "on-click:Panel:b1");

	/* outside every frame: not consumed */
	g_assert_false(lf_ui_manager_pointer_button(u->ui, 0, TRUE, 600, 390));
	g_assert_false(lf_ui_manager_pointer_button(u->ui, 0, FALSE, 600, 390));

	/* a disabled button consumes but does not click, and draws disabled */
	lf_ui_button_set_enabled(LF_UI_BUTTON(button), FALSE);
	g_assert_false(lf_ui_button_get_enabled(LF_UI_BUTTON(button)));
	g_assert_true(lf_ui_manager_pointer_button(u->ui, 0, TRUE, 30, 30));
	g_assert_false(lf_ui_button_is_pressed(LF_UI_BUTTON(button)));
	g_assert_true(lf_ui_manager_pointer_button(u->ui, 0, FALSE, 30, 30));
	assert_log(log, "");
	g_assert_false(lf_ui_button_click(LF_UI_BUTTON(button), 0));
	lf_ui_manager_draw(u->ui, 640, 400);
	g_assert_cmpuint(skin->calls->len, ==, 1);
	g_assert_cmpstr(g_ptr_array_index(skin->calls, 0), ==, "texture classic:OFF.IMG");
	lf_ui_button_set_enabled(LF_UI_BUTTON(button), TRUE);
	g_assert_true(lf_ui_button_click(LF_UI_BUTTON(button), 2));
	assert_log(log, "on-click:Button:b2");

	/* hidden frames take no input */
	lf_ui_frame_hide(panel);
	g_assert_false(lf_ui_manager_pointer_button(u->ui, 0, TRUE, 30, 30));
	lf_ui_frame_show(panel);
	g_ptr_array_set_size(log, 0);

	/* a drag: press, move past the threshold, release */
	g_assert_true(lf_ui_manager_pointer_button(u->ui, 0, TRUE, 402, 202));
	g_assert_true(lf_ui_manager_pointer_move(u->ui, 404, 204));
	assert_log(log, "on-leave:Button");
	lf_ui_manager_pointer_move(u->ui, 450, 250);
	assert_log(log, "on-drag-start:Drag:b0");
	g_assert_true(lf_ui_manager_pointer_button(u->ui, 0, FALSE, 450, 250));
	assert_log(log, "on-drag-stop:Drag:b0");

	/* destroying the pressed frame forgets it */
	lf_ui_manager_pointer_button(u->ui, 0, TRUE, 30, 30);
	lf_ui_manager_destroy_frame(u->ui, panel);
	g_assert_false(lf_ui_manager_pointer_button(u->ui, 0, FALSE, 30, 30));
	lf_ui_manager_set_skin(u->ui, NULL);
}

static void
test_input_keyboard(
	Ui            *u,
	gconstpointer  data
){
	g_autoptr(GPtrArray) log = g_ptr_array_new_with_free_func(g_free);
	LfUiFrame *edit;
	LfUiFrame *plain;

	(void)data;
	edit = make_frame(u->ui, "Frame", "Edit", NULL);
	lf_ui_frame_set_size(edit, 50, 10);
	lf_ui_frame_set_mouse_enabled(edit, TRUE);
	lf_ui_frame_set_keyboard_enabled(edit, TRUE);
	g_assert_true(lf_ui_frame_get_keyboard_enabled(edit));
	lf_ui_frame_set_script(edit, LF_UI_SCRIPT_ON_KEY_DOWN, log_script, log, NULL);
	plain = make_frame(u->ui, "Frame", "Plain", NULL);
	lf_ui_frame_set_size(plain, 50, 10);
	lf_ui_frame_set_point(plain, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 0, 50);
	lf_ui_frame_set_mouse_enabled(plain, TRUE);
	lf_ui_manager_layout(u->ui, 320, 200);

	/* nothing focused: keys go to the game */
	g_assert_false(lf_ui_manager_key(u->ui, "W", TRUE));

	/* clicking a keyboard-enabled frame focuses it */
	lf_ui_manager_pointer_button(u->ui, 0, TRUE, 5, 5);
	lf_ui_manager_pointer_button(u->ui, 0, FALSE, 5, 5);
	g_assert_true(lf_ui_manager_get_focus(u->ui) == edit);
	g_assert_true(lf_ui_manager_key(u->ui, "W", TRUE));
	g_assert_true(lf_ui_manager_key(u->ui, "W", FALSE));
	assert_log(log, "on-key-down:Edit:W");

	/* hidden focus does not consume */
	lf_ui_frame_hide(edit);
	g_assert_false(lf_ui_manager_key(u->ui, "Escape", TRUE));
	lf_ui_frame_show(edit);

	/* clicking elsewhere moves or clears the focus */
	lf_ui_manager_pointer_button(u->ui, 0, TRUE, 5, 55);
	lf_ui_manager_pointer_button(u->ui, 0, FALSE, 5, 55);
	g_assert_null(lf_ui_manager_get_focus(u->ui));
	g_assert_false(lf_ui_manager_key(u->ui, "W", TRUE));
	lf_ui_manager_pointer_button(u->ui, 0, TRUE, 5, 5);
	lf_ui_manager_pointer_button(u->ui, 0, FALSE, 5, 5);
	g_assert_true(lf_ui_manager_get_focus(u->ui) == edit);
	g_assert_false(lf_ui_manager_pointer_button(u->ui, 0, TRUE, 300, 190));
	g_assert_null(lf_ui_manager_get_focus(u->ui));
	assert_log(log, "");
}

static void
test_button_label(
	Ui            *u,
	gconstpointer  data
){
	LfUiFrame *button;
	LfUiFontString *label;
	guint before;

	(void)data;
	button = make_frame(u->ui, "Button", "Okay", NULL);
	g_assert_null(lf_ui_button_get_font_string(LF_UI_BUTTON(button)));
	g_assert_null(lf_ui_button_get_text(LF_UI_BUTTON(button)));
	before = lf_ui_manager_get_frame_count(u->ui);

	lf_ui_button_set_text(LF_UI_BUTTON(button), "OK");
	label = lf_ui_button_get_font_string(LF_UI_BUTTON(button));
	g_assert_nonnull(label);
	g_assert_cmpuint(lf_ui_manager_get_frame_count(u->ui), ==, before + 1);
	g_assert_true(lf_ui_frame_get_parent(LF_UI_FRAME(label)) == button);
	g_assert_cmpstr(lf_ui_font_string_get_text(label), ==, "OK");
	g_assert_cmpint(lf_ui_font_string_get_justify(label), ==, LF_UI_JUSTIFY_CENTER);
	lf_ui_button_set_text(LF_UI_BUTTON(button), "Cancel");
	g_assert_true(lf_ui_button_get_font_string(LF_UI_BUTTON(button)) == label);
	g_assert_cmpstr(lf_ui_button_get_text(LF_UI_BUTTON(button)), ==, "Cancel");
	g_assert_cmpuint(lf_ui_manager_get_frame_count(u->ui), ==, before + 1);

	/* the label can be destroyed alone and comes back */
	lf_ui_manager_destroy_frame(u->ui, LF_UI_FRAME(label));
	g_assert_null(lf_ui_button_get_font_string(LF_UI_BUTTON(button)));
	lf_ui_button_set_text(LF_UI_BUTTON(button), "Again");
	g_assert_nonnull(lf_ui_button_get_font_string(LF_UI_BUTTON(button)));
}

/* ------------------------------------------------------------------ */
/* classic skin                                                         */
/* ------------------------------------------------------------------ */

#define FNT_DATA_START (4 + LF_FNT_GLYPH_COUNT * 4)

/*
 * build_fnt:
 * Fixed cell 6x7; every glyph 3 wide except 'W' (5) and '!' (0);
 * glyph 'A' has its top-left pixel set.
 */
static GBytes *
build_fnt(void)
{
	GByteArray *b;
	guint i;

	b = g_byte_array_new();
	lf_tw_u16(b, 6);
	lf_tw_u16(b, 7);
	for (i = 0; i < LF_FNT_GLYPH_COUNT; i++) {
		guint16 width;

		width = 3;
		if (i == (guint)('W' - 33))
			width = 5;
		else if (i == 0)
			width = 0;
		lf_tw_u16(b, (guint16)(FNT_DATA_START + i * LF_FNT_GLYPH_DATA_LENGTH));
		lf_tw_u16(b, width);
	}
	for (i = 0; i < LF_FNT_GLYPH_COUNT; i++)
		lf_tw_zeros(b, LF_FNT_GLYPH_DATA_LENGTH);
	b->data[FNT_DATA_START + ('A' - 33) * LF_FNT_GLYPH_DATA_LENGTH + 1] = 0x80;
	return g_byte_array_free_to_bytes(b);
}

static void
test_classic_canvas(void)
{
	g_autoptr(LfUiSkinClassic) skin = NULL;
	gfloat w;
	gfloat h;
	gfloat s;

	g_assert_cmpint(lf_ui_skin_classic_compute_scale(0, 1920, 1080), ==, 5);
	g_assert_cmpint(lf_ui_skin_classic_compute_scale(0, 640, 400), ==, 2);
	g_assert_cmpint(lf_ui_skin_classic_compute_scale(0, 639, 400), ==, 1);
	g_assert_cmpint(lf_ui_skin_classic_compute_scale(0, 100, 100), ==, 1);
	/* an explicit scale is an upper bound that still fits the window */
	g_assert_cmpint(lf_ui_skin_classic_compute_scale(3, 100, 100), ==, 1);
	g_assert_cmpint(lf_ui_skin_classic_compute_scale(99, 100, 100), ==, 1);
	g_assert_cmpint(lf_ui_skin_classic_compute_scale(4, 1280, 776), ==, 3);
	g_assert_cmpint(lf_ui_skin_classic_compute_scale(2, 1280, 776), ==, 2);
	g_assert_cmpint(lf_ui_skin_classic_compute_scale(99, 8000, 8000), ==, LF_UI_SKIN_CLASSIC_MAX_SCALE);
	/* unknown window size: as configured */
	g_assert_cmpint(lf_ui_skin_classic_compute_scale(3, 0, 0), ==, 3);

	skin = lf_ui_skin_classic_new();
	g_assert_true(LF_IS_UI_SKIN(skin));
	g_assert_cmpint(lf_ui_skin_get_kind(LF_UI_SKIN(skin)), ==, LF_UI_SKIN_KIND_CLASSIC);
	g_assert_cmpint(lf_ui_skin_classic_get_scale(skin), ==, 0);

	/* the canvas is the window over the whole scale */
	lf_ui_skin_get_canvas(LF_UI_SKIN(skin), 1920, 1080, &w, &h, &s);
	g_assert_cmpfloat(s, ==, 5.0f);
	g_assert_cmpfloat_with_epsilon(w, 384.0f, 1e-4);
	g_assert_cmpfloat_with_epsilon(h, 216.0f, 1e-4);
	lf_ui_skin_classic_set_scale(skin, 2);
	lf_ui_skin_get_canvas(LF_UI_SKIN(skin), 1920, 1080, &w, &h, &s);
	g_assert_cmpfloat(s, ==, 2.0f);
	g_assert_cmpfloat_with_epsilon(w, 960.0f, 1e-4);
	lf_ui_skin_classic_set_scale(skin, -4);
	g_assert_cmpint(lf_ui_skin_classic_get_scale(skin), ==, 0);
	lf_ui_skin_get_canvas(LF_UI_SKIN(skin), 0, 0, &w, &h, &s);
	g_assert_cmpfloat(w, ==, 320.0f);
	g_assert_cmpfloat(h, ==, 200.0f);
	g_assert_cmpfloat(s, ==, 1.0f);
}

static void
test_classic_font_metrics(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfFntFile) fnt = NULL;
	g_autoptr(LfUiSkinClassic) skin = NULL;
	gfloat w;
	gfloat h;

	skin = lf_ui_skin_classic_new();
	g_assert_false(lf_ui_skin_measure_text(LF_UI_SKIN(skin), NULL, "A", &w, &h));
	g_assert_cmpint(lf_ui_skin_classic_get_char_advance(skin, NULL, 'A'), ==, -1);

	bytes = build_fnt();
	fnt = lf_fnt_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	lf_ui_skin_classic_add_font(skin, "font0003", fnt);
	g_assert_cmpuint(lf_ui_skin_classic_get_font_count(skin), ==, 1);
	g_assert_true(lf_ui_skin_classic_get_font(skin, NULL) == fnt);
	g_assert_true(lf_ui_skin_classic_get_font(skin, "FONT0003.FNT") == fnt);
	g_assert_null(lf_ui_skin_classic_get_font(skin, "FONT0001.FNT"));

	/* advances: glyph width + 1; space = fixed width - 1 + 1 */
	g_assert_cmpint(lf_ui_skin_classic_get_char_advance(skin, NULL, 'A'), ==, 4);
	g_assert_cmpint(lf_ui_skin_classic_get_char_advance(skin, NULL, 'W'), ==, 6);
	g_assert_cmpint(lf_ui_skin_classic_get_char_advance(skin, NULL, ' '), ==, 6);
	g_assert_cmpint(lf_ui_skin_classic_get_char_advance(skin, NULL, '!'), ==, 1);
	/* unknown characters fall back to '?'; an unknown font to the default */
	g_assert_cmpint(lf_ui_skin_classic_get_char_advance(skin, NULL, 0x263a), ==, 4);
	g_assert_cmpint(lf_ui_skin_classic_get_char_advance(skin, "FONT0001.FNT", 'W'), ==, 6);

	/* measure: one line, two lines, invalid UTF-8 */
	g_assert_true(lf_ui_skin_measure_text(LF_UI_SKIN(skin), NULL, "AW A", &w, &h));
	g_assert_cmpfloat(w, ==, 20.0f);
	g_assert_cmpfloat(h, ==, 7.0f);
	g_assert_true(lf_ui_skin_measure_text(LF_UI_SKIN(skin), NULL, "A\nAW", &w, &h));
	g_assert_cmpfloat(w, ==, 10.0f);
	g_assert_cmpfloat(h, ==, 15.0f);
	g_assert_true(lf_ui_skin_measure_text(LF_UI_SKIN(skin), NULL, "\xff\xfe", &w, &h));
	g_assert_cmpfloat(w, ==, 8.0f);
	g_assert_true(lf_ui_skin_measure_text(LF_UI_SKIN(skin), NULL, "", &w, &h));
	g_assert_cmpfloat(w, ==, 0.0f);
	g_assert_cmpfloat(h, ==, 7.0f);
}

/* a fixture ARENA2 with fonts, two IMGs, a CIF and an overlay */
typedef struct {
	gchar     *root;
	gchar     *arena2;
	LfVfs     *vfs;
	LfHookBus *hooks;
	LfAssets  *assets;
} Data;

static void
write_file(
	const gchar *dir,
	const gchar *name,
	GBytes      *bytes
){
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;

	path = g_build_filename(dir, name, NULL);
	g_assert_true(g_file_set_contents(path, (const gchar *)g_bytes_get_data(bytes, NULL),
	                                  (gssize)g_bytes_get_size(bytes), &error));
	g_assert_no_error(error);
}

/* a headered IMG of @w x @h with pixels 0, 1, 2, ... */
static GBytes *
build_img(
	gint16 w,
	gint16 h
){
	GByteArray *b;
	gint i;

	b = g_byte_array_new();
	lf_tw_img_header(b, 0, 0, w, h, 0, (guint16)(w * h));
	for (i = 0; i < w * h; i++)
		lf_tw_u8(b, (guint8)(i % 256));
	return g_byte_array_free_to_bytes(b);
}

static void
data_setup(
	Data          *d,
	gconstpointer  unused
){
	g_autoptr(GBytes) fnt = NULL;
	g_autoptr(GBytes) compass = NULL;
	g_autoptr(GBytes) box = NULL;
	g_autoptr(GBytes) cif = NULL;
	g_autoptr(GBytes) a = NULL;
	g_autoptr(GBytes) b = NULL;
	g_autoptr(GrlImage) png = NULL;
	g_autofree gchar *icons = NULL;
	g_autofree gchar *png_path = NULL;
	GByteArray *cat;
	GrlColor color;

	(void)unused;
	d->root = g_dir_make_tmp("lf-ui-XXXXXX", NULL);
	d->arena2 = lf_td_make_arena2(d->root);
	fnt = build_fnt();
	write_file(d->arena2, "FONT0003.FNT", fnt);
	write_file(d->arena2, "font0001.fnt", fnt);
	compass = build_img(9, 4);   /* 8x4 would be 44 bytes: a headerless size */
	write_file(d->arena2, "COMPASS.IMG", compass);
	box = build_img(5, 3);
	write_file(d->arena2, "COMPBOX.IMG", box);

	/* a CIF of two IMG records */
	a = build_img(2, 2);
	b = build_img(3, 1);
	cat = g_byte_array_new();
	g_byte_array_append(cat, g_bytes_get_data(a, NULL), (guint)g_bytes_get_size(a));
	g_byte_array_append(cat, g_bytes_get_data(b, NULL), (guint)g_bytes_get_size(b));
	cif = g_byte_array_free_to_bytes(cat);
	write_file(d->arena2, "TEST.CIF", cif);

	/* a mod overlay with icons/x.png (16x8) */
	icons = g_build_filename(d->root, "mod-x", "icons", NULL);
	g_assert_cmpint(g_mkdir_with_parents(icons, 0700), ==, 0);
	color.r = 200;
	color.g = 10;
	color.b = 10;
	color.a = 255;
	png = grl_image_new_color(16, 8, &color);
	png_path = g_build_filename(icons, "x.png", NULL);
	g_assert_true(grl_image_export(png, png_path));

	d->vfs = lf_vfs_new(d->arena2);
	d->hooks = lf_hook_bus_new();
	d->assets = lf_assets_new(d->vfs, d->hooks);
}

static void
data_teardown(
	Data          *d,
	gconstpointer  unused
){
	(void)unused;
	g_clear_object(&d->assets);
	g_clear_object(&d->hooks);
	g_clear_object(&d->vfs);
	lf_td_rm_rf(d->root);
	g_free(d->root);
	g_free(d->arena2);
}

static void
test_classic_load(
	Data          *d,
	gconstpointer  unused
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfUiSkin) skin = NULL;
	g_autoptr(GrlColor) transparent = NULL;
	g_autoptr(GrlColor) opaque = NULL;
	g_autofree gchar *mod_dir = NULL;
	LfUiSkinClassic *classic;
	GrlImage *image;
	guint w;
	guint h;

	(void)unused;
	skin = lf_ui_skin_new(LF_UI_SKIN_KIND_CLASSIC, &error);
	g_assert_no_error(error);
	classic = LF_UI_SKIN_CLASSIC(skin);

	/* nothing decodes before load */
	g_assert_null(lf_ui_skin_classic_load_image(classic, "classic:COMPASS.IMG", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);

	/* fonts: the two present ones (any case) */
	g_assert_true(lf_ui_skin_load(skin, d->assets, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_ui_skin_classic_get_font_count(classic), ==, 2);
	g_assert_nonnull(lf_ui_skin_classic_get_font(classic, "FONT0001.FNT"));

	/* IMG: size, cache, transparent index 0 */
	g_assert_true(lf_ui_skin_classic_get_image_size(classic, "classic:compass.img", &w, &h, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(w, ==, 9);
	g_assert_cmpuint(h, ==, 4);
	image = lf_ui_skin_classic_load_image(classic, "classic:COMPASS.IMG#1,1,2,2", &error);
	g_assert_no_error(error);
	g_assert_true(image == lf_ui_skin_classic_load_image(classic, "classic:COMPASS.IMG", NULL));
	transparent = grl_image_get_pixel(image, 0, 0);
	opaque = grl_image_get_pixel(image, 1, 0);
	g_assert_cmpuint(transparent->a, ==, 0);
	g_assert_cmpuint(opaque->a, ==, 255);

	/* "?alpha=1": index 1 is cut out instead, index 0 is opaque, and
	 * the image is decoded and cached apart from the plain one */
	{
		g_autoptr(GrlColor) zero = NULL;
		g_autoptr(GrlColor) one = NULL;
		GrlImage *alternate;

		alternate = lf_ui_skin_classic_load_image(classic, "classic:COMPASS.IMG?alpha=1", &error);
		g_assert_no_error(error);
		g_assert_nonnull(alternate);
		g_assert_true(alternate != image);
		zero = grl_image_get_pixel(alternate, 0, 0);
		one = grl_image_get_pixel(alternate, 1, 0);
		g_assert_cmpuint(zero->a, ==, 255);
		g_assert_cmpuint(one->a, ==, 0);
		g_assert_true(alternate == lf_ui_skin_classic_load_image(classic,
		                                                          "classic:COMPASS.IMG?alpha=1#1,1,2,2",
		                                                          NULL));
	}
	g_assert_true(lf_ui_skin_classic_get_image_size(classic, "classic:COMPASS.IMG#2,1,6,3", &w, &h, NULL));
	g_assert_cmpuint(w, ==, 6);
	g_assert_cmpuint(h, ==, 3);
	g_assert_false(lf_ui_skin_classic_get_image_size(classic, "classic:COMPASS.IMG#5,0,5,1", &w, &h, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* CIF records, TEXTURE frames */
	g_assert_true(lf_ui_skin_classic_get_image_size(classic, "cif:TEST.CIF/1/0", &w, &h, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(w, ==, 3);
	g_assert_cmpuint(h, ==, 1);
	g_assert_false(lf_ui_skin_classic_get_image_size(classic, "cif:TEST.CIF/5/0", &w, &h, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_true(lf_ui_skin_classic_get_image_size(classic, "texture:210/1/0", &w, &h, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(w, ==, 8);
	g_assert_cmpuint(h, ==, 4);

	/* mod images come only from the named mod's overlay */
	mod_dir = g_build_filename(d->root, "mod-x", NULL);
	lf_vfs_add_overlay(d->vfs, mod_dir, "mod-x");
	g_assert_true(lf_ui_skin_classic_get_image_size(classic, "mod:mod-x/icons/x.png", &w, &h, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(w, ==, 16);
	g_assert_cmpuint(h, ==, 8);
	g_assert_false(lf_ui_skin_classic_get_image_size(classic, "mod:mod-y/icons/x.png", &w, &h, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* missing files and bad sources */
	g_assert_null(lf_ui_skin_classic_load_image(classic, "classic:NOPE.IMG", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_null(lf_ui_skin_classic_load_image(classic, "nope", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* releasing GPU data without a context is harmless */
	lf_ui_skin_release_gpu(skin);
}

static void
test_classic_load_errors(
	Data          *d,
	gconstpointer  unused
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfUiSkinClassic) skin = NULL;
	g_autofree gchar *path = NULL;
	g_autoptr(GBytes) junk = NULL;

	(void)unused;
	skin = lf_ui_skin_classic_new();

	/* a corrupt font is an error */
	junk = g_bytes_new_static("xy", 2);
	write_file(d->arena2, "FONT0000.FNT", junk);
	g_assert_false(lf_ui_skin_load(LF_UI_SKIN(skin), d->assets, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_nonnull(strstr(error->message, "FONT0000.FNT"));
	g_clear_error(&error);

	/* the default font is required */
	path = g_build_filename(d->arena2, "FONT0000.FNT", NULL);
	g_assert_cmpint(g_remove(path), ==, 0);
	g_clear_pointer(&path, g_free);
	path = g_build_filename(d->arena2, "FONT0003.FNT", NULL);
	g_assert_cmpint(g_remove(path), ==, 0);
	g_assert_false(lf_ui_skin_load(LF_UI_SKIN(skin), d->assets, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

static void
test_skin_new_and_load_skin(
	Data          *d,
	gconstpointer  unused
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(LfUiSkin) modern = NULL;
	g_autoptr(LfUiSkin) bogus = NULL;
	LfUiSkin *skin;

	(void)unused;
	modern = lf_ui_skin_new(LF_UI_SKIN_KIND_MODERN, &error);
	g_assert_no_error(error);
	g_assert_true(LF_IS_UI_SKIN_MODERN(modern));
	g_assert_cmpint(lf_ui_skin_get_kind(modern), ==, LF_UI_SKIN_KIND_MODERN);
	bogus = lf_ui_skin_new((LfUiSkinKind)99, &error);
	g_assert_null(bogus);
	g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
	g_clear_error(&error);

	/* load_skin: ui.scale follows the configuration */
	config = lf_config_new();
	g_assert_true(lf_config_set_from_string(config, "ui.scale", "3", &error));
	ui = lf_ui_manager_new(config, d->hooks);
	g_assert_true(lf_ui_manager_load_skin(ui, d->assets, &error));
	g_assert_no_error(error);
	skin = lf_ui_manager_get_skin(ui);
	g_assert_true(LF_IS_UI_SKIN_CLASSIC(skin));
	g_assert_cmpint(lf_ui_skin_classic_get_scale(LF_UI_SKIN_CLASSIC(skin)), ==, 3);
	g_assert_true(lf_config_set_from_string(config, "ui.scale", "0", &error));
	g_assert_cmpint(lf_ui_skin_classic_get_scale(LF_UI_SKIN_CLASSIC(skin)), ==, 0);
	lf_ui_manager_layout(ui, 1920, 1080);
	g_assert_cmpfloat(lf_ui_manager_get_canvas_scale(ui), ==, 5.0f);

	/* ui.skin=modern loads the modern skin; ui.scale follows it too */
	g_assert_true(lf_config_set_from_string(config, "ui.skin", "modern", &error));
	g_assert_true(lf_ui_manager_load_skin(ui, d->assets, &error));
	g_assert_no_error(error);
	skin = lf_ui_manager_get_skin(ui);
	g_assert_true(LF_IS_UI_SKIN_MODERN(skin));
	g_assert_cmpint(lf_ui_skin_modern_get_scale(LF_UI_SKIN_MODERN(skin)), ==, 0);
	lf_ui_manager_layout(ui, 1920, 1080);
	g_assert_cmpfloat_with_epsilon(lf_ui_manager_get_canvas_scale(ui),
	                               (gfloat)LF_UI_SKIN_MODERN_REF_HEIGHT / 200.0f, 1e-4);
	g_assert_true(lf_config_set_from_string(config, "ui.scale", "2", &error));
	g_assert_cmpint(lf_ui_skin_modern_get_scale(LF_UI_SKIN_MODERN(skin)), ==, 2);
	lf_ui_manager_layout(ui, 1920, 1080);
	g_assert_cmpfloat(lf_ui_manager_get_canvas_scale(ui), ==, 2.0f);
}

/* ui.theme: nicks, palettes, the config property, and a rejected nick */
static void
test_ui_theme(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfConfig) config = NULL;
	const LfUiThemePalette *ellesmere;
	const LfUiThemePalette *gilt;
	LfUiTheme theme;
	gint value;

	g_assert_true(lf_enum_from_nick(LF_TYPE_UI_THEME, "ellesmere", &value));
	g_assert_cmpint(value, ==, (gint)LF_UI_THEME_ELLESMERE);
	g_assert_true(lf_enum_from_nick(LF_TYPE_UI_THEME, "gilt", &value));
	g_assert_cmpint(value, ==, (gint)LF_UI_THEME_GILT);
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_UI_THEME, LF_UI_THEME_GILT), ==, "gilt");

	ellesmere = lf_ui_theme_get_palette(LF_UI_THEME_ELLESMERE);
	gilt = lf_ui_theme_get_palette(LF_UI_THEME_GILT);
	g_assert_nonnull(ellesmere);
	g_assert_nonnull(gilt);
	/* teal accent: green leads red. gilt: red leads green */
	g_assert_cmpfloat(ellesmere->accent[1], >, ellesmere->accent[0]);
	g_assert_cmpfloat(ellesmere->accent[1], >, ellesmere->accent[2]);
	g_assert_cmpfloat(gilt->rim_top[0], >, gilt->rim_top[1]);
	g_assert_cmpfloat(gilt->rim_top[1], >, gilt->rim_top[2]);

	lf_ui_theme_set_active(LF_UI_THEME_GILT);
	g_assert_cmpint((gint)lf_ui_theme_get_active(), ==, (gint)LF_UI_THEME_GILT);
	lf_ui_theme_set_active((LfUiTheme)99);
	g_assert_cmpint((gint)lf_ui_theme_get_active(), ==, (gint)LF_UI_THEME_ELLESMERE);

	config = lf_config_new();
	theme = LF_UI_THEME_GILT;
	g_object_get(config, "ui-theme", &theme, NULL);
	g_assert_cmpint((gint)theme, ==, (gint)LF_UI_THEME_ELLESMERE);
	g_assert_true(lf_config_set_from_string(config, "ui.theme", "gilt", &error));
	g_assert_no_error(error);
	g_object_get(config, "ui-theme", &theme, NULL);
	g_assert_cmpint((gint)theme, ==, (gint)LF_UI_THEME_GILT);
	g_assert_false(lf_config_set_from_string(config, "ui.theme", "nope", &error));
	g_assert_nonnull(error);
	g_clear_error(&error);
	g_object_get(config, "ui-theme", &theme, NULL);
	g_assert_cmpint((gint)theme, ==, (gint)LF_UI_THEME_GILT);
}

/* the modern skin: fractional canvas, theme sizes, headless metrics */
static void
test_modern_canvas(void)
{
	g_autoptr(LfUiSkinModern) skin = NULL;
	gfloat w;
	gfloat h;
	gfloat s;

	g_assert_cmpfloat_with_epsilon(lf_ui_skin_modern_compute_scale(0, 1920, 1080), 3.6f, 1e-4);
	g_assert_cmpfloat_with_epsilon(lf_ui_skin_modern_compute_scale(0, 1280, 720), 3.6f, 1e-4);
	g_assert_cmpfloat_with_epsilon(lf_ui_skin_modern_compute_scale(0, 2560, 1440), 3.6f, 1e-4);
	g_assert_cmpfloat(lf_ui_skin_modern_compute_scale(0, 640, 400), ==, 2.0f);
	g_assert_cmpfloat(lf_ui_skin_modern_compute_scale(0, 32, 20), ==, LF_UI_SKIN_MODERN_MIN_SCALE);
	g_assert_cmpfloat(lf_ui_skin_modern_compute_scale(0, 0, 0), ==, 1.0f);
	/* M7: an explicit scale is an upper bound, 320x200 still fits */
	g_assert_cmpfloat(lf_ui_skin_modern_compute_scale(3, 1280, 720), ==, 3.0f);
	g_assert_cmpfloat_with_epsilon(lf_ui_skin_modern_compute_scale(99, 1920, 1080), 5.4f, 1e-4);
	g_assert_cmpfloat(lf_ui_skin_modern_compute_scale(3, 100, 100), ==,
	                  MAX(100.0f / 320.0f, LF_UI_SKIN_MODERN_MIN_SCALE));
	g_assert_cmpfloat(lf_ui_skin_modern_compute_scale(3, 0, 0), ==, 3.0f);
	g_assert_cmpfloat(lf_ui_skin_modern_compute_scale(99, 0, 0), ==,
	                  (gfloat)LF_UI_SKIN_CLASSIC_MAX_SCALE);

	skin = lf_ui_skin_modern_new();
	g_assert_true(LF_IS_UI_SKIN(skin));
	g_assert_cmpint(lf_ui_skin_get_kind(LF_UI_SKIN(skin)), ==, LF_UI_SKIN_KIND_MODERN);
	g_assert_cmpint(lf_ui_skin_modern_get_scale(skin), ==, 0);
	g_assert_true(LF_IS_UI_SKIN_CLASSIC(lf_ui_skin_modern_get_classic(skin)));

	/* 1920x1080 holds the 1280x720 pixel size (3.6), canvas 533.3 x 300 */
	lf_ui_skin_get_canvas(LF_UI_SKIN(skin), 1920, 1080, &w, &h, &s);
	g_assert_cmpfloat_with_epsilon(s, 3.6f, 1e-4);
	g_assert_cmpfloat_with_epsilon(h, 1080.0f / 3.6f, 1e-3);
	g_assert_cmpfloat_with_epsilon(w, 1920.0f / 3.6f, 1e-3);
	/* 2560x1440 uses the same pixel size, so the canvas is larger than 720p */
	lf_ui_skin_get_canvas(LF_UI_SKIN(skin), 1280, 720, &w, &h, &s);
	g_assert_cmpfloat_with_epsilon(h, 200.0f, 1e-3);
	lf_ui_skin_get_canvas(LF_UI_SKIN(skin), 2560, 1440, &w, &h, &s);
	g_assert_cmpfloat_with_epsilon(s, 3.6f, 1e-4);
	g_assert_cmpfloat_with_epsilon(h, 400.0f, 1e-2);
	g_assert_cmpfloat(h, >, 200.0f);
	g_assert_cmpfloat_with_epsilon(w, 2560.0f / 3.6f, 1e-2);
	lf_ui_skin_modern_set_scale(skin, 4);
	lf_ui_skin_get_canvas(LF_UI_SKIN(skin), 1920, 1080, &w, &h, &s);
	g_assert_cmpfloat(s, ==, 4.0f);
	g_assert_cmpfloat_with_epsilon(w, 480.0f, 1e-4);
	lf_ui_skin_modern_set_scale(skin, -1);
	g_assert_cmpint(lf_ui_skin_modern_get_scale(skin), ==, 0);
	lf_ui_skin_get_canvas(LF_UI_SKIN(skin), 0, 0, &w, &h, &s);
	g_assert_cmpfloat(w, ==, 320.0f);
	g_assert_cmpfloat(h, ==, 200.0f);
	g_assert_cmpfloat(s, ==, 1.0f);
}

static void
test_modern_load_and_metrics(
	Data          *d,
	gconstpointer  unused
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfUiSkinModern) skin = NULL;
	LfUiSkinClassic *classic;
	LfUiRect rect;
	gfloat w;
	gfloat h;

	(void)unused;
	skin = lf_ui_skin_modern_new();

	/* nothing loaded: sizes have a default, measuring has no metrics */
	g_assert_cmpfloat(lf_ui_skin_modern_get_font_size(skin, NULL), ==,
	                  LF_UI_SKIN_MODERN_DEFAULT_FONT_SIZE);
	g_assert_false(lf_ui_skin_measure_text(LF_UI_SKIN(skin), NULL, "A", &w, &h));

	/* load: the classic fonts and art come with it, art filtered smoothly */
	g_assert_true(lf_ui_skin_load(LF_UI_SKIN(skin), d->assets, &error));
	g_assert_no_error(error);
	classic = lf_ui_skin_modern_get_classic(skin);
	g_assert_cmpuint(lf_ui_skin_classic_get_font_count(classic), ==, 2);
	g_assert_true(lf_ui_skin_classic_get_image_size(classic, "classic:COMPASS.IMG", NULL, NULL, &error));
	g_assert_no_error(error);

	/* sizes: classic ids keep the FNT height (the fixture's is 7); the
	 * theme names follow libregnum's default theme */
	g_assert_cmpfloat(lf_ui_skin_modern_get_font_size(skin, NULL), ==, 7.0f);
	g_assert_cmpfloat(lf_ui_skin_modern_get_font_size(skin, "FONT0001.FNT"), ==, 7.0f);
	g_assert_cmpfloat(lf_ui_skin_modern_get_font_size(skin, "FONT0004.FNT"), ==, 7.0f);
	g_assert_cmpfloat(lf_ui_skin_modern_get_font_size(skin, "normal"), ==,
	                  16.0f / LF_UI_SKIN_MODERN_THEME_FONT_DIVISOR);
	g_assert_cmpfloat(lf_ui_skin_modern_get_font_size(skin, "LARGE"), ==,
	                  24.0f / LF_UI_SKIN_MODERN_THEME_FONT_DIVISOR);

	/* headless measuring: the classic metrics scaled to the size */
	g_assert_true(lf_ui_skin_measure_text(LF_UI_SKIN(skin), NULL, "AW A", &w, &h));
	g_assert_cmpfloat(w, ==, 20.0f);
	g_assert_cmpfloat(h, ==, 7.0f);
	g_assert_true(lf_ui_skin_measure_text(LF_UI_SKIN(skin), NULL, "A\nAW", &w, &h));
	g_assert_cmpfloat(w, ==, 10.0f);
	g_assert_cmpfloat(h, ==, 15.0f);
	g_assert_true(lf_ui_skin_measure_text(LF_UI_SKIN(skin), "normal", "AW A", &w, &h));
	g_assert_cmpfloat_with_epsilon(w, 20.0f * 8.0f / 7.0f, 1e-4);
	g_assert_cmpfloat(h, ==, 8.0f);
	g_assert_true(lf_ui_skin_measure_text(LF_UI_SKIN(skin), NULL, "", &w, &h));
	g_assert_cmpfloat(w, ==, 0.0f);
	g_assert_cmpfloat(h, ==, 7.0f);

	/* drawing outside a pass does nothing (and needs no context) */
	rect.x = 0.0f;
	rect.y = 0.0f;
	rect.width = 10.0f;
	rect.height = 10.0f;
	lf_ui_skin_draw_text(LF_UI_SKIN(skin), NULL, "A", &rect, LF_UI_JUSTIFY_LEFT, NULL);
	lf_ui_skin_release_gpu(LF_UI_SKIN(skin));
}

/* ------------------------------------------------------------------ */
/* the HUD                                                              */
/* ------------------------------------------------------------------ */

typedef struct {
	Ui         u;
	LfSession *session;
} Hud;

static void
hud_setup(
	Hud           *h,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;

	ui_setup(&h->u, data);
	/* a bare session: look, character and message signal work */
	h->session = (LfSession *)g_object_new(LF_TYPE_SESSION, NULL);
	g_assert_true(lf_ui_hud_create(h->u.ui, h->session, &error));
	g_assert_no_error(error);
}

static void
hud_teardown(
	Hud           *h,
	gconstpointer  data
){
	ui_teardown(&h->u, data);
	g_clear_object(&h->session);
}

static const gchar *
source_of(
	LfUiManager *ui,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(ui, name);
	g_assert_nonnull(frame);
	return lf_ui_texture_get_source(LF_UI_TEXTURE(frame));
}

static void
test_hud_create(
	Hud           *h,
	gconstpointer  data
){
	static const gchar *const names[] = {
		LF_UI_HUD_NAME, LF_UI_HUD_COMPASS_NAME, "HudCompassStrip", "HudCompassBox",
		LF_UI_HUD_VITALS_NAME, "HudHealthBar", "HudFatigueBar", "HudMagickaBar",
		LF_UI_HUD_MESSAGES_NAME, "HudMessageRow1", "HudMessageRow8",
		LF_UI_HUD_CROSSHAIR_NAME, "HudCrosshairHorizontal", "HudCrosshairVertical"
	};
	g_autoptr(GError) error = NULL;
	LfUiFrame *hud;
	guint i;

	(void)data;
	for (i = 0; i < G_N_ELEMENTS(names); i++) {
		if (lf_ui_manager_get_frame(h->u.ui, names[i]) == NULL)
			g_error("HUD frame %s missing", names[i]);
	}
	hud = lf_ui_manager_get_frame(h->u.ui, LF_UI_HUD_NAME);
	g_assert_cmpint(lf_ui_frame_get_strata(hud), ==, LF_UI_STRATA_LOW);
	g_assert_true(lf_ui_frame_is_event_registered(hud, "SPACE_CHANGED"));
	g_assert_true(lf_ui_frame_is_event_registered(hud, "PLAYER_ENTERING_WORLD"));
	g_assert_cmpstr(source_of(h->u.ui, "HudCompassBox"), ==, "classic:COMPBOX.IMG");

	/* once only */
	g_assert_false(lf_ui_hud_create(h->u.ui, h->session, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);

	/* layout on the 320x200 canvas */
	lf_ui_manager_layout(h->u.ui, 320, 200);
	assert_rect(lf_ui_manager_get_frame(h->u.ui, LF_UI_HUD_COMPASS_NAME), 320 - 69, 200 - 17, 69, 17);
	assert_rect(lf_ui_manager_get_frame(h->u.ui, "HudCompassStrip"), 320 - 69 + 2, 200 - 17 + 2, 65, 14);
	assert_rect(lf_ui_manager_get_frame(h->u.ui, LF_UI_HUD_VITALS_NAME), 10, 200 - 10 - 32, 20, 32);
	assert_rect(lf_ui_manager_get_frame(h->u.ui, "HudFatigueBar"), 18, 200 - 10 - 32, 4, 32);
	assert_rect(lf_ui_manager_get_frame(h->u.ui, LF_UI_HUD_CROSSHAIR_NAME), 155.5f, 95.5f, 9, 9);

	/* the HUD never takes the pointer */
	g_assert_null(lf_ui_manager_get_frame_at(h->u.ui, 160, 100));

	/* an addon may destroy it; it can then be built again */
	lf_ui_manager_destroy_frame(h->u.ui, hud);
	g_assert_false(lf_ui_hud_add_message(h->u.ui, "gone"));
	g_assert_false(lf_ui_hud_set_vitals(h->u.ui, 1, 1, 1));
	g_assert_cmpuint(lf_ui_hud_get_message_count(h->u.ui), ==, 0);
	g_clear_error(&error);
	g_assert_true(lf_ui_hud_create(h->u.ui, h->session, &error));
	g_assert_no_error(error);
}

static void
test_hud_compass(
	Hud           *h,
	gconstpointer  data
){
	(void)data;
	g_assert_cmpfloat_with_epsilon(lf_ui_hud_heading_from_yaw(0.0f), 180.0f, 1e-4);
	g_assert_cmpfloat_with_epsilon(lf_ui_hud_heading_from_yaw(90.0f), 90.0f, 1e-4);
	g_assert_cmpfloat_with_epsilon(lf_ui_hud_heading_from_yaw(180.0f), 0.0f, 1e-4);
	g_assert_cmpfloat_with_epsilon(lf_ui_hud_heading_from_yaw(270.0f), 270.0f, 1e-4);
	g_assert_cmpfloat_with_epsilon(lf_ui_hud_heading_from_yaw(-90.0f), 270.0f, 1e-4);
	g_assert_cmpfloat_with_epsilon(lf_ui_hud_heading_from_yaw(540.0f), 0.0f, 1e-4);

	/* M5 detect markers: ahead in the middle, the right hand (yaw - 90)
	 * at the right edge, behind clamped to an edge */
	g_assert_cmpfloat_with_epsilon(lf_ui_hud_marker_lerp(0.0f, 0.0f), 0.5f, 1e-4);
	g_assert_cmpfloat_with_epsilon(lf_ui_hud_marker_lerp(0.0f, -90.0f), 1.0f, 1e-4);
	g_assert_cmpfloat_with_epsilon(lf_ui_hud_marker_lerp(0.0f, 90.0f), 0.0f, 1e-4);
	g_assert_cmpfloat_with_epsilon(lf_ui_hud_marker_lerp(0.0f, -45.0f), 0.75f, 1e-4);
	g_assert_cmpfloat_with_epsilon(lf_ui_hud_marker_lerp(350.0f, 10.0f), 0.5f - 20.0f / 180.0f,
	                               1e-4);
	g_assert_cmpfloat_with_epsilon(lf_ui_hud_marker_lerp(0.0f, 170.0f), 0.0f, 1e-4);
	g_assert_false(lf_ui_frame_is_shown(lf_ui_manager_get_frame(h->u.ui, "HudCompassMarker0")));

	/* yaw 0 (south): scroll 258 * 180 / 360 */
	g_assert_cmpstr(source_of(h->u.ui, "HudCompassStrip"), ==, "classic:COMPASS.IMG#129,0,64,14");

	/* facing east, then north after an update */
	lf_session_set_player_look(h->session, 90.0f, 0.0f);
	lf_ui_manager_update(h->u.ui, 0.016);
	g_assert_cmpstr(source_of(h->u.ui, "HudCompassStrip"), ==, "classic:COMPASS.IMG#64,0,64,14");
	lf_session_set_player_look(h->session, 180.0f, 0.0f);
	lf_ui_manager_fire_event(h->u.ui, "SPACE_CHANGED", NULL);
	g_assert_cmpstr(source_of(h->u.ui, "HudCompassStrip"), ==, "classic:COMPASS.IMG#0,0,64,14");

	/* a hidden compass is not updated */
	lf_ui_frame_hide(lf_ui_manager_get_frame(h->u.ui, LF_UI_HUD_COMPASS_NAME));
	lf_session_set_player_look(h->session, 90.0f, 0.0f);
	lf_ui_manager_update(h->u.ui, 0.016);
	g_assert_cmpstr(source_of(h->u.ui, "HudCompassStrip"), ==, "classic:COMPASS.IMG#0,0,64,14");
}

static void
test_hud_vitals_crosshair(
	Hud           *h,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfUiFrame *crosshair;

	(void)data;
	g_assert_cmpstr(source_of(h->u.ui, "HudHealthBar"), ==, "classic:MAIN03I0.IMG#0,0,4,32");
	g_assert_true(lf_ui_hud_set_vitals(h->u.ui, 0.5f, 2.0f, 0.0f));
	g_assert_cmpstr(source_of(h->u.ui, "HudHealthBar"), ==, "classic:MAIN03I0.IMG#0,16,4,16");
	g_assert_cmpstr(source_of(h->u.ui, "HudFatigueBar"), ==, "classic:MAIN04I0.IMG#0,0,4,32");
	g_assert_false(lf_ui_frame_is_shown(lf_ui_manager_get_frame(h->u.ui, "HudMagickaBar")));
	lf_ui_manager_layout(h->u.ui, 320, 200);
	assert_rect(lf_ui_manager_get_frame(h->u.ui, "HudHealthBar"), 10, 200 - 10 - 16, 4, 16);
	g_assert_true(lf_ui_hud_set_vitals(h->u.ui, 1.0f, 1.0f, 0.25f));
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(h->u.ui, "HudMagickaBar")));
	g_assert_cmpstr(source_of(h->u.ui, "HudMagickaBar"), ==, "classic:MAIN05I0.IMG#0,24,4,8");

	/* ui.crosshair at creation and live */
	crosshair = lf_ui_manager_get_frame(h->u.ui, LF_UI_HUD_CROSSHAIR_NAME);
	g_assert_true(lf_ui_frame_is_shown(crosshair));
	g_assert_true(lf_config_set_from_string(h->u.config, "ui.crosshair", "false", &error));
	g_assert_false(lf_ui_frame_is_shown(crosshair));
	g_assert_true(lf_config_set_from_string(h->u.config, "ui.crosshair", "true", &error));
	g_assert_true(lf_ui_frame_is_shown(crosshair));
	g_assert_no_error(error);
}

typedef struct {
	guint  count;
	gchar *text;
} MessageSeen;

static gboolean
on_player_message(
	LfHookEvent *event,
	gpointer     user_data
){
	MessageSeen *seen;

	seen = (MessageSeen *)user_data;
	if (g_strcmp0(lf_hook_event_get_string(event, "event"), "PLAYER_MESSAGE") != 0)
		return FALSE;
	seen->count++;
	g_free(seen->text);
	seen->text = g_strdup(lf_hook_event_get_string(event, "text"));
	return FALSE;
}

static const gchar *
row_text(
	Hud  *h,
	guint row
){
	g_autofree gchar *name = NULL;
	LfUiFrame *frame;

	name = g_strdup_printf("HudMessageRow%u", row);
	frame = lf_ui_manager_get_frame(h->u.ui, name);
	if (!lf_ui_frame_is_shown(frame))
		return NULL;
	return lf_ui_font_string_get_text(LF_UI_FONT_STRING(frame));
}

static void
test_hud_messages(
	Hud           *h,
	gconstpointer  data
){
	MessageSeen seen;
	guint i;

	(void)data;
	memset(&seen, 0, sizeof(seen));
	lf_hook_bus_connect(h->u.hooks, LF_HOOK_UI_EVENT, on_player_message, &seen, NULL, 0);

	/* the session's message signal feeds the queue and the UI event */
	lf_session_post_message(h->session, "This door is locked.");
	g_assert_cmpuint(lf_ui_hud_get_message_count(h->u.ui), ==, 1);
	g_assert_cmpuint(seen.count, ==, 1);
	g_assert_cmpstr(seen.text, ==, "This door is locked.");
	lf_ui_manager_update(h->u.ui, 0.0);
	g_assert_cmpstr(row_text(h, 1), ==, "This door is locked.");
	g_assert_null(row_text(h, 2));

	/* it stays LF_UI_HUD_MESSAGE_SECONDS, then scrolls away for a second */
	lf_ui_manager_update(h->u.ui, LF_UI_HUD_MESSAGE_SECONDS - 0.1);
	g_assert_cmpuint(lf_ui_hud_get_message_count(h->u.ui), ==, 1);
	lf_ui_manager_update(h->u.ui, 1.0);
	g_assert_cmpuint(lf_ui_hud_get_message_count(h->u.ui), ==, 1);
	lf_ui_manager_update(h->u.ui, 0.2);
	g_assert_cmpuint(lf_ui_hud_get_message_count(h->u.ui), ==, 0);
	g_assert_null(row_text(h, 1));

	/* two at once: the second leaves one pop delay after the first */
	g_assert_true(lf_ui_hud_add_message(h->u.ui, "one"));
	g_assert_true(lf_ui_hud_add_message(h->u.ui, "two"));
	lf_ui_manager_update(h->u.ui, 0.0);
	g_assert_cmpstr(row_text(h, 1), ==, "one");
	g_assert_cmpstr(row_text(h, 2), ==, "two");
	lf_ui_manager_update(h->u.ui, LF_UI_HUD_MESSAGE_SECONDS + LF_UI_HUD_MESSAGE_POP_SECONDS + 0.1);
	g_assert_cmpuint(lf_ui_hud_get_message_count(h->u.ui), ==, 1);
	g_assert_cmpstr(row_text(h, 1), ==, "two");
	lf_ui_manager_update(h->u.ui, LF_UI_HUD_MESSAGE_POP_SECONDS);
	g_assert_cmpuint(lf_ui_hud_get_message_count(h->u.ui), ==, 0);

	/* a long queue shows ROWS + 1 rows and drains faster */
	for (i = 0; i < 12; i++) {
		g_autofree gchar *text = g_strdup_printf("m%u", i);

		lf_ui_hud_add_message(h->u.ui, text);
	}
	lf_ui_manager_update(h->u.ui, 0.0);
	g_assert_cmpstr(row_text(h, 8), ==, "m7");
	lf_ui_manager_update(h->u.ui, 1.0);
	/* 5 late rows: the countdown runs 5x faster */
	g_assert_cmpuint(lf_ui_hud_get_message_count(h->u.ui), ==, 12);
	lf_ui_manager_update(h->u.ui, 0.2);
	g_assert_cmpuint(lf_ui_hud_get_message_count(h->u.ui), <, 12);
	g_assert_cmpuint(seen.count, ==, 15);

	/* a message posted with its own time (ui.shop-quality-hud-delay) */
	lf_ui_manager_update(h->u.ui, 60.0);
	g_assert_cmpuint(lf_ui_hud_get_message_count(h->u.ui), ==, 0);
	g_assert_cmpfloat(lf_session_get_message_seconds(h->session), ==, 0.0);
	lf_session_post_message_for(h->session, "Rusty relics lie about.", 9.0);
	g_assert_cmpfloat(lf_session_get_message_seconds(h->session), ==, 0.0);
	g_assert_cmpuint(lf_ui_hud_get_message_count(h->u.ui), ==, 1);
	lf_ui_manager_update(h->u.ui, LF_UI_HUD_MESSAGE_SECONDS + LF_UI_HUD_MESSAGE_POP_SECONDS + 0.5);
	g_assert_cmpuint(lf_ui_hud_get_message_count(h->u.ui), ==, 1);
	lf_ui_manager_update(h->u.ui, 9.0 + LF_UI_HUD_MESSAGE_POP_SECONDS -
	                     (LF_UI_HUD_MESSAGE_SECONDS + LF_UI_HUD_MESSAGE_POP_SECONDS + 0.5) + 0.1);
	g_assert_cmpuint(lf_ui_hud_get_message_count(h->u.ui), ==, 0);
	/* one second is shorter than the default */
	g_assert_true(lf_ui_hud_add_message_for(h->u.ui, "brief", 1.0));
	lf_ui_manager_update(h->u.ui, 1.0 + LF_UI_HUD_MESSAGE_POP_SECONDS + 0.1);
	g_assert_cmpuint(lf_ui_hud_get_message_count(h->u.ui), ==, 0);
	g_free(seen.text);
}

/* a TEXT.RSC with record 1010: "Hi %pcn, %pcf %xyz" \n "Second" | "alt" */
static GBytes *
build_text_rsc(void)
{
	static const gchar first[] = "Hi %pcn, %pcf %xyz";
	GByteArray *b;
	guint32 offset;

	offset = 2 + 2 * 6;
	b = g_byte_array_new();
	lf_tw_u16(b, 2 * 6);
	lf_tw_u16(b, 1010);
	lf_tw_u32(b, offset);
	lf_tw_u16(b, 0xffff);
	lf_tw_u32(b, 0);
	lf_tw_bytes(b, first, strlen(first));
	lf_tw_u8(b, 0x00);
	lf_tw_bytes(b, "Second", 6);
	lf_tw_u8(b, 0xff);
	lf_tw_bytes(b, "alt", 3);
	lf_tw_u8(b, 0xfe);
	return g_byte_array_free_to_bytes(b);
}

static void
test_hud_text_record(
	Hud           *h,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfTextRsc) text = NULL;
	g_autoptr(GPtrArray) tokens = NULL;
	g_auto(GStrv) lines = NULL;
	g_auto(GStrv) anonymous = NULL;

	(void)data;
	bytes = build_text_rsc();
	text = lf_text_rsc_new_from_bytes(bytes, &error);
	g_assert_no_error(error);

	/* formatting: macro stubs, first subrecord only */
	lf_session_set_player_character(h->session, "Ada Lovelace", "Spellsword");
	tokens = lf_text_rsc_get_tokens(text, 1010, &error);
	g_assert_no_error(error);
	lines = lf_ui_hud_format_text_tokens(tokens, h->session);
	g_assert_cmpuint(g_strv_length(lines), ==, 2);
	g_assert_cmpstr(lines[0], ==, "Hi Ada Lovelace, Ada %xyz");
	g_assert_cmpstr(lines[1], ==, "Second");
	anonymous = lf_ui_hud_format_text_tokens(tokens, NULL);
	g_assert_cmpstr(anonymous[0], ==, "Hi %pcn, %pcf %xyz");

	/* queued line by line */
	g_assert_true(lf_ui_hud_add_text_record(h->u.ui, text, 1010, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_ui_hud_get_message_count(h->u.ui), ==, 2);
	g_assert_false(lf_ui_hud_add_text_record(h->u.ui, text, 4242, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* the bare session has no data to read TEXT.RSC from */
	g_assert_false(lf_ui_hud_add_text_record(h->u.ui, NULL, 1010, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

/* a frame held past the manager's end releases the HUD state cleanly */
static void
test_hud_outlives_manager(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LfHookBus) hooks = lf_hook_bus_new();
	g_autoptr(LfSession) session = NULL;
	LfUiManager *ui;
	LfUiFrame *held;

	session = (LfSession *)g_object_new(LF_TYPE_SESSION, NULL);
	ui = lf_ui_manager_new(config, hooks);
	g_assert_true(lf_ui_hud_create(ui, session, &error));
	g_assert_no_error(error);
	held = (LfUiFrame *)g_object_ref(lf_ui_manager_get_frame(ui, LF_UI_HUD_NAME));
	g_object_unref(ui);
	g_assert_null(lf_ui_frame_get_manager(held));
	lf_session_post_message(session, "nobody listens");
	g_object_unref(held);
	g_assert_true(lf_config_set_from_string(config, "ui.crosshair", "false", &error));
	lf_session_post_message(session, "still nobody");
}

/* the HUD with the classic skin over the synthetic data */
static void
test_hud_with_classic_skin(
	Data          *d,
	gconstpointer  unused
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GBytes) strip = NULL;

	(void)unused;
	config = lf_config_new();
	ui = lf_ui_manager_new(config, d->hooks);
	g_assert_true(lf_ui_manager_load_skin(ui, d->assets, &error));
	g_assert_no_error(error);
	session = (LfSession *)g_object_new(LF_TYPE_SESSION, NULL);

	/* the skin's strip size (here 330x10) replaces the default 322x14 */
	strip = build_img(330, 10);
	write_file(d->arena2, "COMPASS.IMG", strip);
	g_assert_true(lf_ui_hud_create(ui, session, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(source_of(ui, "HudCompassStrip"), ==, "classic:COMPASS.IMG#129,0,64,10");
	lf_ui_manager_layout(ui, 640, 400);
	assert_rect(lf_ui_manager_get_frame(ui, "HudCompassStrip"), 320 - 69 + 2, 200 - 17 + 2, 65, 10);

	/* message rows size themselves with the FNT metrics */
	lf_ui_hud_add_message(ui, "AW A");
	lf_ui_manager_update(ui, 0.0);
	lf_ui_manager_layout(ui, 640, 400);
	assert_rect(lf_ui_manager_get_frame(ui, "HudMessageRow1"), 160 - 10, 4, 20, 7);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/ui/texture-source/parse", test_source_parse);
	g_test_add_func("/ui/texture-source/errors", test_source_errors);
	g_test_add("/ui/manager/create", Ui, NULL, ui_setup, test_manager_create, ui_teardown);
	g_test_add("/ui/manager/destroy", Ui, NULL, ui_setup, test_manager_destroy, ui_teardown);
	g_test_add("/ui/manager/reparent", Ui, NULL, ui_setup, test_manager_reparent, ui_teardown);
	g_test_add("/ui/layout/anchors", Ui, NULL, ui_setup, test_layout_anchors, ui_teardown);
	g_test_add("/ui/layout/stretch-scale-cycle", Ui, NULL, ui_setup,
	           test_layout_stretch_scale_cycle, ui_teardown);
	g_test_add("/ui/layout/font-string", Ui, NULL, ui_setup, test_layout_font_string, ui_teardown);
	g_test_add("/ui/strata/order", Ui, NULL, ui_setup, test_strata_order, ui_teardown);
	g_test_add("/ui/strata/level-subtree", Ui, NULL, ui_setup, test_level_subtree, ui_teardown);
	g_test_add("/ui/events/dispatch", Ui, NULL, ui_setup, test_events, ui_teardown);
	g_test_add("/ui/frame/visibility-scripts", Ui, NULL, ui_setup,
	           test_visibility_and_scripts, ui_teardown);
	g_test_add("/ui/input/pointer", Ui, NULL, ui_setup, test_input_pointer, ui_teardown);
	g_test_add("/ui/input/keyboard", Ui, NULL, ui_setup, test_input_keyboard, ui_teardown);
	g_test_add("/ui/button/label", Ui, NULL, ui_setup, test_button_label, ui_teardown);
	g_test_add_func("/ui/skin/classic/canvas", test_classic_canvas);
	g_test_add_func("/ui/skin/classic/font-metrics", test_classic_font_metrics);
	g_test_add("/ui/skin/classic/load", Data, NULL, data_setup, test_classic_load, data_teardown);
	g_test_add("/ui/skin/classic/load-errors", Data, NULL, data_setup,
	           test_classic_load_errors, data_teardown);
	g_test_add_func("/ui/skin/modern/canvas", test_modern_canvas);
	g_test_add_func("/ui/theme/palette", test_ui_theme);
	g_test_add("/ui/skin/modern/load-and-metrics", Data, NULL, data_setup,
	           test_modern_load_and_metrics, data_teardown);
	g_test_add("/ui/skin/new-and-load-skin", Data, NULL, data_setup,
	           test_skin_new_and_load_skin, data_teardown);
	g_test_add("/ui/hud/create", Hud, NULL, hud_setup, test_hud_create, hud_teardown);
	g_test_add("/ui/hud/compass", Hud, NULL, hud_setup, test_hud_compass, hud_teardown);
	g_test_add("/ui/hud/vitals-crosshair", Hud, NULL, hud_setup, test_hud_vitals_crosshair,
	           hud_teardown);
	g_test_add("/ui/hud/messages", Hud, NULL, hud_setup, test_hud_messages, hud_teardown);
	g_test_add("/ui/hud/text-record", Hud, NULL, hud_setup, test_hud_text_record, hud_teardown);
	g_test_add_func("/ui/hud/outlives-manager", test_hud_outlives_manager);
	g_test_add("/ui/hud/classic-skin", Data, NULL, data_setup, test_hud_with_classic_skin,
	           data_teardown);

	return g_test_run();
}
