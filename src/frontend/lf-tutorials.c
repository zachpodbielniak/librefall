/*
 * lf-tutorials.c - first-use tutorial popups
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.6.  The catalogue below (librefall's own text, not
 * Daggerfall's) becomes LrgTutorial objects of text steps in an
 * LrgTutorialManager, whose completion set is the profile's seen state
 * (lrg_tutorial_manager_save_progress(), a small YAML list).  The
 * session's hooks trigger them: window openings arrive as the UI's
 * WINDOW_OPENED event (LF_HOOK_UI_EVENT with "window"), the rest as
 * their own hook points.  See docs/frontend/tutorials.org.
 */

#include "librefall.h"

#include <libregnum.h>
#include <errno.h>
#include <string.h>
#include <glib/gstdio.h>

#define TUTORIALS_DATA_KEY "lf-tutorials"
#define MAX_PAGES (3)

/* one built-in tutorial: an id, a title, what triggers it and its pages */
typedef struct {
	const gchar *id;
	const gchar *name;
	const gchar *trigger;      /* in words, for the Tutorials page */
	LfHookPoint  point;        /* LF_HOOK_UI_EVENT: a window opening */
	const gchar *window;       /* the window's nick for LF_HOOK_UI_EVENT */
	const gchar *pages[MAX_PAGES];
} TutorialDef;

static const TutorialDef catalogue[] = {
	{ "inventory", "Your belongings", "the inventory opens", LF_HOOK_UI_EVENT, "inventory",
	  { "Everything you carry is listed here. Click an item to pick it up, then click the paper doll to "
	    "wear or wield it, or the list to put it back.",
	    "The weight you carry slows you down once it passes your limit. Drop what you do not need, or "
	    "sell it in a shop.", NULL } },
	{ "character", "Your character", "the character sheet opens", LF_HOOK_UI_EVENT, "character-sheet",
	  { "Your attributes, skills and level are shown here. Skills rise as you use them; when enough of "
	    "your class's skills rise you reach the next level.", NULL, NULL } },
	{ "spellbook", "The spellbook", "the spellbook opens", LF_HOOK_UI_EVENT, "spellbook",
	  { "Your spells are listed here with their cost in spell points. Pick one to make it ready, then "
	    "cast it with the cast key.",
	    "New spells are bought or made at a Mages Guild once you are a member.", NULL } },
	{ "first-spell", "Casting", "you cast your first spell", LF_HOOK_SPELL_CAST, NULL,
	  { "A ready spell is released where you look. Spell points come back as you rest; watch the blue "
	    "bar.", NULL, NULL } },
	{ "first-dungeon", "Dungeons", "you enter your first dungeon", LF_HOOK_DUNGEON_ENTER, NULL,
	  { "Dungeons are large and easy to get lost in. The automap draws what you have seen; open it often.",
	    "Doors, levers and moving platforms open the way on. You can always rest, but foes may find you.",
	    NULL } },
	{ "first-town", "Towns", "you enter your first town", LF_HOOK_LOCATION_ENTER, NULL,
	  { "Shops, taverns, guilds and temples line the streets. Ask the townspeople about places and they "
	    "point you on your way.", NULL, NULL } },
	{ "travel-map", "Travelling", "the travel map opens", LF_HOOK_UI_EVENT, "travel-map",
	  { "Pick a place on the map to travel there. Travelling cautiously is slower but safer; inns cost "
	    "gold but keep you fresh.", NULL, NULL } },
	{ "rest", "Resting", "the rest window opens", LF_HOOK_UI_EVENT, "rest",
	  { "Rest to heal and to win back your spell points, or loiter to let time pass. Foes nearby keep "
	    "you awake.", NULL, NULL } },
	{ "quest-log", "Quests", "the quest log opens", LF_HOOK_UI_EVENT, "quest-log",
	  { "Your quests are listed here with what to do next. Track one to see its way on the screen.",
	    NULL, NULL } },
	{ "talk", "Conversation", "you talk to someone", LF_HOOK_UI_EVENT, "talk",
	  { "Ask about news, places, people and work. How you speak matters: a polite tone pleases nobles, "
	    "a blunt one the common folk.", NULL, NULL } },
	{ "level-up", "A new level", "you reach a new level", LF_HOOK_LEVEL_UP, NULL,
	  { "You grew stronger. Spend the bonus points on the attributes your class needs most.", NULL,
	    NULL } }
};

/*
 * The frame each page points at (G7): the part of the window the page
 * talks about.  A page with a target gets a libregnum highlight step
 * (lrg_tutorial_step_new_highlight(), outline) before its text step; the
 * popup outlines the frame while the page shows.
 */
static const struct {
	const gchar *id;
	const gchar *targets[MAX_PAGES];
} highlights[] = {
	{ "inventory", { "InventoryWindowLocalList", "InventoryWindowPaperDoll", NULL } },
	{ "character", { "CharacterSheetPrimarySkills", NULL, NULL } },
	{ "spellbook", { "SpellbookWindowCost", "SpellbookWindowBuy", NULL } },
	{ "travel-map", { "TravelMapWindowRegion", NULL, NULL } },
	{ "rest", { "RestWindowMain", NULL, NULL } },
	{ "quest-log", { "QuestLogWindowTrack", NULL, NULL } },
	{ "talk", { "TalkWindowTellMeAbout", NULL, NULL } }
};

/* the page's target frame in the catalogue, NULL for none */
static const gchar *
catalogue_target(
	const gchar *id,
	guint        page
){
	guint i;

	for (i = 0; id != NULL && page < MAX_PAGES && i < G_N_ELEMENTS(highlights); i++)
		if (strcmp(highlights[i].id, id) == 0)
			return highlights[i].targets[page];
	return NULL;
}

enum {
	SIGNAL_PENDING,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

struct _LfTutorials {
	GObject             parent_instance;

	LfSession          *session;     /* weak pointer */
	LfHookBus          *hooks;       /* owned while hooks are connected */
	GArray             *hook_ids;    /* guint */
	LrgTutorialManager *manager;     /* owned */
	gchar              *path;
	gboolean            broken;      /* the file could not be read: never written */
	gchar              *pending;
	guint               page;
};

G_DEFINE_FINAL_TYPE(LfTutorials, lf_tutorials, G_TYPE_OBJECT)

static const TutorialDef *
find_def(const gchar *id)
{
	guint i;

	for (i = 0; id != NULL && i < G_N_ELEMENTS(catalogue); i++)
		if (strcmp(catalogue[i].id, id) == 0)
			return &catalogue[i];
	return NULL;
}

static void
lf_tutorials_dispose(GObject *object)
{
	LfTutorials *self;
	guint i;

	self = LF_TUTORIALS(object);
	if (self->hooks != NULL) {
		for (i = 0; i < self->hook_ids->len; i++)
			lf_hook_bus_disconnect(self->hooks, g_array_index(self->hook_ids, guint, i));
		g_array_set_size(self->hook_ids, 0);
	}
	g_clear_object(&self->hooks);
	g_clear_object(&self->manager);
	if (self->session != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
	self->session = NULL;

	G_OBJECT_CLASS(lf_tutorials_parent_class)->dispose(object);
}

static void
lf_tutorials_finalize(GObject *object)
{
	LfTutorials *self;

	self = LF_TUTORIALS(object);
	g_array_unref(self->hook_ids);
	g_free(self->path);
	g_free(self->pending);

	G_OBJECT_CLASS(lf_tutorials_parent_class)->finalize(object);
}

static void
lf_tutorials_class_init(LfTutorialsClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_tutorials_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_tutorials_finalize;

	/* documented in lf-tutorials.h */
	signals[SIGNAL_PENDING] = g_signal_new("pending", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
	                                       NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
lf_tutorials_init(LfTutorials *self)
{
	self->session = NULL;
	self->hooks = NULL;
	self->hook_ids = g_array_new(FALSE, FALSE, sizeof(guint));
	self->manager = NULL;
	self->path = NULL;
	self->broken = FALSE;
	self->pending = NULL;
	self->page = 0;
}

/* writes the seen file (never over one that could not be read) */
static void
save_seen(LfTutorials *self)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;

	if (self->broken || self->path == NULL)
		return;
	dir = g_path_get_dirname(self->path);
	if (g_mkdir_with_parents(dir, 0755) != 0) {
		g_warning("tutorials: cannot create %s: %s", dir, g_strerror(errno));
		return;
	}
	if (!lrg_tutorial_manager_save_progress(self->manager, self->path, &error))
		g_warning("tutorials: %s", error->message);
}

/* --- triggers --- */

/* the hook's tutorial, when one is about this event */
static const TutorialDef *
def_for_event(
	LfHookPoint  point,
	LfHookEvent *event
){
	const gchar *window;
	guint i;

	if (point == LF_HOOK_UI_EVENT) {
		if (g_strcmp0(lf_hook_event_get_string(event, "event"), "WINDOW_OPENED") != 0)
			return NULL;
		window = lf_hook_event_get_string(event, "window");
		for (i = 0; i < G_N_ELEMENTS(catalogue); i++)
			if (catalogue[i].point == LF_HOOK_UI_EVENT && g_strcmp0(catalogue[i].window, window) == 0)
				return &catalogue[i];
		return NULL;
	}
	/* only the player's own first spell */
	if (point == LF_HOOK_SPELL_CAST &&
	    g_strcmp0(lf_hook_event_get_string(event, "caster-kind"), "player") != 0)
		return NULL;
	for (i = 0; i < G_N_ELEMENTS(catalogue); i++)
		if (catalogue[i].point == point)
			return &catalogue[i];
	return NULL;
}

/* every trigger hook; never consumes, never denies */
static gboolean
on_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	LfTutorials *self;
	const TutorialDef *def;

	self = LF_TUTORIALS(user_data);
	def = def_for_event(lf_hook_event_get_point(event), event);
	if (def != NULL)
		lf_tutorials_trigger(self, def->id);
	return FALSE;
}

static void
connect_hook(
	LfTutorials *self,
	LfHookPoint  point
){
	guint id;

	id = lf_hook_bus_connect_full(self->hooks, point, "tutorials", on_hook, self, NULL,
	                              LF_HOOK_PRIORITY_LATE);
	g_array_append_val(self->hook_ids, id);
}

LfTutorials *
lf_tutorials_new(
	LfSession   *session,
	const gchar *path
){
	g_autoptr(GError) error = NULL;
	LfTutorials *self;
	guint i;
	guint p;

	g_return_val_if_fail(session == NULL || LF_IS_SESSION(session), NULL);

	self = (LfTutorials *)g_object_new(LF_TYPE_TUTORIALS, NULL);
	self->manager = lrg_tutorial_manager_new();

	/* --- the catalogue: one text step a page --- */
	for (i = 0; i < G_N_ELEMENTS(catalogue); i++) {
		g_autoptr(LrgTutorial) tutorial = NULL;

		tutorial = lrg_tutorial_new(catalogue[i].id, catalogue[i].name);
		lrg_tutorial_set_description(tutorial, catalogue[i].trigger);
		lrg_tutorial_set_repeatable(tutorial, TRUE);
		for (p = 0; p < MAX_PAGES && catalogue[i].pages[p] != NULL; p++) {
			LrgTutorialStep *step;
			const gchar *target;

			/* G7: the highlight step first, when the page points at a part of the window */
			target = catalogue_target(catalogue[i].id, p);
			if (target != NULL) {
				step = lrg_tutorial_step_new_highlight(target, LRG_HIGHLIGHT_STYLE_OUTLINE);
				lrg_tutorial_add_step(tutorial, step);
				lrg_tutorial_step_free(step);
			}
			/* the tutorial keeps a copy */
			step = lrg_tutorial_step_new_text(catalogue[i].pages[p], NULL);
			lrg_tutorial_add_step(tutorial, step);
			lrg_tutorial_step_free(step);
		}
		lrg_tutorial_manager_register(self->manager, tutorial);
	}

	/* --- the profile's seen state --- */
	self->path = path != NULL ? g_strdup(path) :
	             lf_profile_build_data_path(lf_profile_get_active(), LF_TUTORIALS_FILE_NAME);
	if (g_file_test(self->path, G_FILE_TEST_EXISTS) &&
	    !lrg_tutorial_manager_load_progress(self->manager, self->path, &error)) {
		g_warning("tutorials: %s: %s (it is left as it is)", self->path, error->message);
		self->broken = TRUE;
	}

	/* --- the triggers --- */
	if (session != NULL) {
		self->session = session;
		g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
		if (lf_session_get_hooks(session) != NULL) {
			self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
			connect_hook(self, LF_HOOK_UI_EVENT);
			connect_hook(self, LF_HOOK_SPELL_CAST);
			connect_hook(self, LF_HOOK_DUNGEON_ENTER);
			connect_hook(self, LF_HOOK_LOCATION_ENTER);
			connect_hook(self, LF_HOOK_LEVEL_UP);
		}
	}
	return self;
}

LfTutorials *
lf_tutorials_attach(LfSession *session)
{
	LfTutorials *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_tutorials_get_for_session(session);
	if (self != NULL)
		return self;
	self = lf_tutorials_new(session, NULL);
	g_object_set_data_full(G_OBJECT(session), TUTORIALS_DATA_KEY, self, g_object_unref);
	return self;
}

LfTutorials *
lf_tutorials_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfTutorials *)g_object_get_data(G_OBJECT(session), TUTORIALS_DATA_KEY);
}

gchar **
lf_tutorials_list(LfTutorials *self)
{
	GPtrArray *out;
	guint i;

	g_return_val_if_fail(LF_IS_TUTORIALS(self), NULL);

	out = g_ptr_array_new();
	for (i = 0; i < G_N_ELEMENTS(catalogue); i++)
		g_ptr_array_add(out, g_strdup(catalogue[i].id));
	g_ptr_array_add(out, NULL);
	return (gchar **)g_ptr_array_free(out, FALSE);
}

const gchar *
lf_tutorials_get_name(
	LfTutorials *self,
	const gchar *id
){
	LrgTutorial *tutorial;

	g_return_val_if_fail(LF_IS_TUTORIALS(self), NULL);
	tutorial = id != NULL ? lrg_tutorial_manager_get_tutorial(self->manager, id) : NULL;
	return tutorial != NULL ? lrg_tutorial_get_name(tutorial) : NULL;
}

const gchar *
lf_tutorials_get_trigger(
	LfTutorials *self,
	const gchar *id
){
	LrgTutorial *tutorial;

	g_return_val_if_fail(LF_IS_TUTORIALS(self), NULL);
	tutorial = id != NULL ? lrg_tutorial_manager_get_tutorial(self->manager, id) : NULL;
	return tutorial != NULL ? lrg_tutorial_get_description(tutorial) : NULL;
}

/* the @page'th text step of @tutorial (highlight steps are not pages); @out_target gets the
 * highlight step before it, NULL for none */
static LrgTutorialStep *
text_step(
	LrgTutorial  *tutorial,
	guint         page,
	const gchar **out_target
){
	const gchar *target;
	guint seen;
	guint i;

	target = NULL;
	seen = 0;
	for (i = 0; i < lrg_tutorial_get_step_count(tutorial); i++) {
		LrgTutorialStep *step;

		step = lrg_tutorial_get_step(tutorial, i);
		if (lrg_tutorial_step_get_step_type(step) == LRG_TUTORIAL_STEP_HIGHLIGHT) {
			target = lrg_tutorial_step_get_target_id(step);
			continue;
		}
		if (seen == page) {
			if (out_target != NULL)
				*out_target = target;
			return step;
		}
		seen++;
		target = NULL;
	}
	return NULL;
}

guint
lf_tutorials_get_page_count(
	LfTutorials *self,
	const gchar *id
){
	LrgTutorial *tutorial;
	guint count;

	g_return_val_if_fail(LF_IS_TUTORIALS(self), 0);
	tutorial = id != NULL ? lrg_tutorial_manager_get_tutorial(self->manager, id) : NULL;
	if (tutorial == NULL)
		return 0;
	count = 0;
	while (text_step(tutorial, count, NULL) != NULL)
		count++;
	return count;
}

const gchar *
lf_tutorials_get_page(
	LfTutorials *self,
	const gchar *id,
	guint        page
){
	LrgTutorial *tutorial;
	LrgTutorialStep *step;

	g_return_val_if_fail(LF_IS_TUTORIALS(self), NULL);
	tutorial = id != NULL ? lrg_tutorial_manager_get_tutorial(self->manager, id) : NULL;
	step = tutorial != NULL ? text_step(tutorial, page, NULL) : NULL;
	return step != NULL ? lrg_tutorial_step_get_text(step) : NULL;
}

const gchar *
lf_tutorials_get_page_target(
	LfTutorials *self,
	const gchar *id,
	guint        page
){
	const gchar *target;
	LrgTutorial *tutorial;

	g_return_val_if_fail(LF_IS_TUTORIALS(self), NULL);
	tutorial = id != NULL ? lrg_tutorial_manager_get_tutorial(self->manager, id) : NULL;
	target = NULL;
	if (tutorial != NULL)
		text_step(tutorial, page, &target);
	return target;
}

gboolean
lf_tutorials_is_seen(
	LfTutorials *self,
	const gchar *id
){
	g_return_val_if_fail(LF_IS_TUTORIALS(self), FALSE);
	return id != NULL && lrg_tutorial_manager_is_completed(self->manager, id);
}

gboolean
lf_tutorials_set_seen(
	LfTutorials *self,
	const gchar *id,
	gboolean     seen
){
	g_return_val_if_fail(LF_IS_TUTORIALS(self), FALSE);

	if (find_def(id) == NULL)
		return FALSE;
	if (seen)
		lrg_tutorial_manager_mark_completed(self->manager, id);
	else
		lrg_tutorial_manager_clear_completion(self->manager, id);
	save_seen(self);
	return TRUE;
}

void
lf_tutorials_reset(LfTutorials *self)
{
	g_return_if_fail(LF_IS_TUTORIALS(self));

	lrg_tutorial_manager_clear_all_completions(self->manager);
	/* a reset is the player's wish: an unreadable file is replaced now */
	self->broken = FALSE;
	save_seen(self);
}

gboolean
lf_tutorials_is_enabled(LfTutorials *self)
{
	g_return_val_if_fail(LF_IS_TUTORIALS(self), FALSE);

	return self->session != NULL &&
	       lf_config_get_hud_piece(lf_session_get_config(self->session), "ui-tutorials");
}

/* @id becomes pending at its first page */
static void
make_pending(
	LfTutorials *self,
	const gchar *id
){
	g_free(self->pending);
	self->pending = g_strdup(id);
	self->page = 0;
	g_signal_emit(self, signals[SIGNAL_PENDING], 0, id);
}

gboolean
lf_tutorials_trigger(
	LfTutorials *self,
	const gchar *id
){
	g_return_val_if_fail(LF_IS_TUTORIALS(self), FALSE);

	if (find_def(id) == NULL || !lf_tutorials_is_enabled(self) || self->pending != NULL ||
	    lf_tutorials_is_seen(self, id))
		return FALSE;
	make_pending(self, id);
	return TRUE;
}

gboolean
lf_tutorials_show(
	LfTutorials *self,
	const gchar *id
){
	g_return_val_if_fail(LF_IS_TUTORIALS(self), FALSE);

	if (find_def(id) == NULL)
		return FALSE;
	make_pending(self, id);
	return TRUE;
}

const gchar *
lf_tutorials_get_pending(LfTutorials *self)
{
	g_return_val_if_fail(LF_IS_TUTORIALS(self), NULL);
	return self->pending;
}

guint
lf_tutorials_get_current_page(LfTutorials *self)
{
	g_return_val_if_fail(LF_IS_TUTORIALS(self), 0);
	return self->page;
}

gboolean
lf_tutorials_next_page(LfTutorials *self)
{
	g_return_val_if_fail(LF_IS_TUTORIALS(self), FALSE);

	if (self->pending == NULL)
		return FALSE;
	if (self->page + 1 < lf_tutorials_get_page_count(self, self->pending)) {
		self->page++;
		return TRUE;
	}
	lf_tutorials_close(self);
	return FALSE;
}

void
lf_tutorials_close(LfTutorials *self)
{
	g_autofree gchar *id = NULL;

	g_return_if_fail(LF_IS_TUTORIALS(self));

	if (self->pending == NULL)
		return;
	id = g_steal_pointer(&self->pending);
	self->page = 0;
	lf_tutorials_set_seen(self, id, TRUE);
}
