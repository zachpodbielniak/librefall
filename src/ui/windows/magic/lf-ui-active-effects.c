/*
 * lf-ui-active-effects.c - the HUD's active spell icons
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Daggerfall Unity's HUDActiveSpells (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity) with its "classic"
 * icon positioning: a pool of 24 icons of 16x16 from the user's
 * ICON00I0.IMG; spells the player cast on itself in rows from (27, 16)
 * to the right (24 units apart, 12 per row, rows growing down), every
 * other bundle (spells of others, diseases, poisons, held items) from
 * (27, 177), rows growing up.  A bundle shows when one of its effects
 * wants an icon (#LfEffectProperties.show_spell_icon) and has rounds
 * left or comes from an equipped item; its icon is the bundle's.  Icons
 * of bundles with fewer than two rounds left blink every quarter second
 * while the game runs (not items; not while a window pauses the game).
 *
 * The frame covers the HUD canvas without taking clicks.  The icons
 * follow the player's #LfEffectManager::bundle-assigned and
 * ::bundle-removed at once and are checked again on every UI update
 * (rounds pass, the player is replaced by a new game or a load).  The
 * view state lives in w->effects_state (EffectsState).  See
 * docs/ui/magic-windows.org.
 */

#include "librefall.h"
#include "ui/windows/magic/lf-ui-magic-private.h"

#define AE_POOL              (24)
#define AE_SIZE              (16.0f)
#define AE_STEP              (24.0f)
#define AE_COLUMNS           (12)
#define AE_SELF_X            (27.0f)
#define AE_SELF_Y            (16.0f)
#define AE_OTHER_Y           (177.0f)
#define AE_BLINK_SECONDS     (0.25)

/* one icon of the last refresh */
typedef struct {
	gboolean shown;
	gboolean expiring;     /* blinks */
	gboolean self;
	gchar   *name;         /* the bundle's name without a leading '!' */
} EffectIcon;

/* the view state (w->effects_state) */
typedef struct {
	LfUiWindows *w;                  /* borrowed: the state lives inside it */
	gdouble      blink_timer;
	gboolean     blink_on;
	GWeakRef     manager;            /* the effect manager connected to */
	gulong       assigned_id;
	gulong       removed_id;
	EffectIcon   icons[AE_POOL];
	guint        self_count;
	guint        other_count;
} EffectsState;

static void
disconnect_manager(EffectsState *state)
{
	LfEffectManager *manager;

	manager = (LfEffectManager *)g_weak_ref_get(&state->manager);
	if (manager != NULL) {
		if (state->assigned_id != 0)
			g_signal_handler_disconnect(manager, state->assigned_id);
		if (state->removed_id != 0)
			g_signal_handler_disconnect(manager, state->removed_id);
		g_object_unref(manager);
	}
	state->assigned_id = 0;
	state->removed_id = 0;
	g_weak_ref_set(&state->manager, NULL);
}

static void
effects_state_free(gpointer data)
{
	EffectsState *state;
	guint i;

	state = (EffectsState *)data;
	disconnect_manager(state);
	g_weak_ref_clear(&state->manager);
	for (i = 0; i < AE_POOL; i++)
		g_free(state->icons[i].name);
	g_free(state);
}

static EffectsState *
ae_state(LfUiWindows *w)
{
	return (EffectsState *)w->effects_state;
}

/* the most rounds any effect of @bundle has left (GetMaxRoundsRemaining) */
static gint
max_rounds(LfLiveBundle *bundle)
{
	guint count;
	guint i;
	gint most;

	most = 0;
	count = lf_live_bundle_get_effect_count(bundle);
	for (i = 0; i < count; i++) {
		LfEffect *effect;

		effect = lf_live_bundle_get_effect(bundle, i);
		if (effect != NULL && lf_effect_get_rounds_remaining(effect) > most)
			most = lf_effect_get_rounds_remaining(effect);
	}
	return most;
}

/* ShowIcon: an effect wants an icon and runs, or the bundle is an item's */
static gboolean
shows_icon(LfLiveBundle *bundle)
{
	guint count;
	guint i;

	count = lf_live_bundle_get_effect_count(bundle);
	for (i = 0; i < count; i++) {
		LfEffect *effect;

		effect = lf_live_bundle_get_effect(bundle, i);
		if (effect == NULL || !lf_effect_get_properties(effect)->show_spell_icon)
			continue;
		if (lf_effect_get_rounds_remaining(effect) >= 0 ||
		    lf_live_bundle_get_from_equipped_item(bundle) != NULL)
			return TRUE;
	}
	return FALSE;
}

/* places icon @pool as the @n-th of its row set (AlignIcons) */
static void
place_icon(
	LfUiWindows *w,
	guint        pool,
	guint        n,
	gboolean     self
){
	LfUiFrame *icon;
	LfUiFrame *holder;
	gfloat x;
	gfloat y;
	gfloat row;

	icon = lf_ui_win_getf(w, LF_TYPE_UI_TEXTURE, "%s%u", "HudActiveEffectsIcon", pool);
	holder = lf_ui_win_get(w, self ? "HudActiveEffectsSelf" : "HudActiveEffectsOthers", LF_TYPE_UI_FRAME);
	if (icon == NULL || holder == NULL)
		return;
	/* the icon belongs to its row set's holder, which the HUD layout
	 * places (the player's own effects and the others' are two pieces) */
	if (lf_ui_frame_get_parent(icon) != holder) {
		lf_ui_frame_set_parent(icon, holder);
		lf_ui_frame_clear_all_points(icon);
	}
	row = (gfloat)(n / AE_COLUMNS);
	x = AE_STEP * (gfloat)(n % AE_COLUMNS);
	y = self ? AE_STEP * row : -AE_STEP * row;

	/* refreshes run every UI update: re-anchor only on a move, so the
	 * layout is not invalidated each frame */
	if (lf_ui_frame_get_point_count(icon) == 1) {
		gfloat old_x;
		gfloat old_y;

		lf_ui_frame_get_point(icon, 0, NULL, NULL, NULL, &old_x, &old_y);
		if (old_x == x && old_y == y)
			return;
	}
	lf_ui_win_place(icon, x, y, AE_SIZE, AE_SIZE);
}

/* blinking: expiring icons follow the blink unless the game is held */
static void
apply_blink(
	LfUiWindows  *w,
	EffectsState *state
){
	gboolean paused;
	guint i;

	paused = lf_ui_windows_any_open(w->ui);
	for (i = 0; i < AE_POOL; i++) {
		g_autofree gchar *name = NULL;
		gboolean visible;

		name = g_strdup_printf("HudActiveEffectsIcon%u", i);
		visible = state->icons[i].shown &&
		          (!state->icons[i].expiring || paused || state->blink_on);
		lf_ui_win_set_shown(w, name, visible);
	}
}

static void
on_bundle_changed(
	LfEffectManager *manager,
	LfLiveBundle    *bundle,
	gpointer         user_data
);

/* follows the current player's effect manager */
static LfEffectManager *
follow_manager(
	EffectsState     *state,
	LfUiMagicContext *ctx
){
	LfEffectManager *connected;

	connected = (LfEffectManager *)g_weak_ref_get(&state->manager);
	if (connected != NULL)
		g_object_unref(connected);
	if (connected == ctx->effects)
		return ctx->effects;
	disconnect_manager(state);
	if (ctx->effects == NULL)
		return NULL;
	g_weak_ref_set(&state->manager, ctx->effects);
	/* no reference on the windows state: the state's notify disconnects */
	state->assigned_id = g_signal_connect(ctx->effects, "bundle-assigned",
	                                      G_CALLBACK(on_bundle_changed), state);
	state->removed_id = g_signal_connect(ctx->effects, "bundle-removed",
	                                     G_CALLBACK(on_bundle_changed), state);
	return ctx->effects;
}

/*
 * refresh:
 * UpdateIcons: the player's live bundles sorted into the self and the
 * other rows, in bundle order, up to the pool's 24 icons.
 */
static void
refresh(LfUiWindows *w)
{
	g_auto(LfUiMagicContext) ctx = { NULL, NULL, NULL, NULL, NULL, NULL };
	EffectsState *state;
	LfEffectManager *manager;
	guint count;
	guint pool;
	guint i;

	state = ae_state(w);
	if (state == NULL)
		return;
	for (i = 0; i < AE_POOL; i++) {
		state->icons[i].shown = FALSE;
		g_clear_pointer(&state->icons[i].name, g_free);
	}
	state->self_count = 0;
	state->other_count = 0;

	manager = NULL;
	if (lf_ui_magic_context(w, &ctx))
		manager = follow_manager(state, &ctx);
	else
		disconnect_manager(state);
	count = manager != NULL ? lf_effect_manager_get_bundle_count(manager) : 0;
	pool = 0;
	for (i = 0; i < count && pool < AE_POOL; i++) {
		g_autofree gchar *source = NULL;
		g_autofree gchar *name = NULL;
		LfLiveBundle *bundle;
		EffectIcon *icon;
		const gchar *bundle_name;

		bundle = lf_effect_manager_get_bundle(manager, i);
		if (bundle == NULL || !shows_icon(bundle))
			continue;
		icon = &state->icons[pool];
		icon->shown = TRUE;
		icon->self = lf_live_bundle_get_caster(bundle) != NULL &&
		             lf_live_bundle_get_caster(bundle) == LF_ENTITY(ctx.player);
		icon->expiring = max_rounds(bundle) < 2 &&
		                 lf_live_bundle_get_from_equipped_item(bundle) == NULL;
		bundle_name = lf_live_bundle_get_name(bundle);
		while (bundle_name != NULL && *bundle_name == '!')
			bundle_name++;
		icon->name = g_strdup(bundle_name);

		source = lf_ui_magic_icon_source(w, lf_live_bundle_get_icon_index(bundle));
		name = g_strdup_printf("HudActiveEffectsIcon%u", pool);
		lf_ui_win_set_source(w, name, source);
		place_icon(w, pool, icon->self ? state->self_count : state->other_count, icon->self);
		if (icon->self)
			state->self_count++;
		else
			state->other_count++;
		pool++;
	}
	apply_blink(w, state);
}

static void
on_bundle_changed(
	LfEffectManager *manager,
	LfLiveBundle    *bundle,
	gpointer         user_data
){
	EffectsState *state;

	(void)manager;
	(void)bundle;
	state = (EffectsState *)user_data;
	refresh(state->w);
}

/* OnUpdate: the blink timer, and the icons (rounds pass every minute) */
static void
on_update(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	EffectsState *state;
	gdouble delta;

	(void)frame;
	(void)slot;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = ae_state(w);
	if (state != NULL) {
		delta = 0.0;
		if (args != NULL)
			delta = lf_hook_event_get_double(args, "delta",
			                                 lf_hook_event_get_double(args, "elapsed", 0.0));
		if (delta > 0.0) {
			state->blink_timer += delta;
			while (state->blink_timer > AE_BLINK_SECONDS) {
				state->blink_timer -= AE_BLINK_SECONDS;
				state->blink_on = !state->blink_on;
			}
		}
		refresh(w);
		/* an effect waiting for the player's choice gets its window */
		lf_ui_effect_choice_poll(w);
	}
	lf_ui_windows_state_unref(w);
}

/*
 * lf_ui_active_effects_create:
 * HudActiveEffects (the HUD canvas, under HudFrame when it exists) >
 * HudActiveEffectsIcon0 .. 23.
 */
LfUiFrame *
lf_ui_active_effects_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *parent;
	LfUiFrame *frame;
	LfUiFrame *holder;
	EffectsState *state;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_ACTIVE_EFFECTS_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already",
		            LF_UI_ACTIVE_EFFECTS_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);
	parent = lf_ui_manager_get_frame(ui, LF_UI_HUD_NAME);
	frame = lf_ui_manager_create_frame(ui, "Frame", LF_UI_ACTIVE_EFFECTS_NAME, parent, NULL,
	                                   error);
	if (frame == NULL)
		return NULL;
	if (parent == NULL)
		lf_ui_frame_set_strata(frame, LF_UI_STRATA_LOW);
	lf_ui_frame_set_point(frame, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 0.0f, 0.0f);
	lf_ui_frame_set_size(frame, LF_UI_WIN_NATIVE_W, LF_UI_WIN_NATIVE_H);
	lf_ui_frame_set_mouse_enabled(frame, FALSE);

	/* the two row sets' holders, the HUD layout's "effects" and
	 * "effects-others" pieces: classic places (27, 16) and (27, 177) of
	 * the 320x200 canvas, the bottom one kept to the bottom edge */
	holder = lf_ui_win_make(w, "Frame", "HudActiveEffectsSelf", frame, &local);
	if (holder != NULL) {
		lf_ui_frame_set_size(holder, AE_SIZE, AE_SIZE);
		lf_ui_frame_set_point(holder, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, AE_SELF_X, AE_SELF_Y);
		lf_ui_frame_set_mouse_enabled(holder, FALSE);
	}
	holder = local == NULL ? lf_ui_win_make(w, "Frame", "HudActiveEffectsOthers", frame, &local) : NULL;
	if (holder != NULL) {
		lf_ui_frame_set_size(holder, AE_SIZE, AE_SIZE);
		lf_ui_frame_set_point(holder, LF_UI_POINT_BOTTOM_LEFT, parent, LF_UI_POINT_BOTTOM_LEFT, AE_SELF_X,
		                      -(LF_UI_WIN_NATIVE_H - AE_OTHER_Y - AE_SIZE));
		lf_ui_frame_set_mouse_enabled(holder, FALSE);
	}

	/* the icon pool, hidden until a bundle needs it */
	for (i = 0; i < AE_POOL && local == NULL; i++) {
		g_autofree gchar *name = NULL;
		LfUiFrame *icon;

		name = g_strdup_printf("HudActiveEffectsIcon%u", i);
		icon = lf_ui_win_make(w, "Texture", name, lf_ui_manager_get_frame(ui, "HudActiveEffectsSelf"), &local);
		if (icon == NULL)
			break;
		lf_ui_win_place(icon, 0.0f, 0.0f, AE_SIZE, AE_SIZE);
		lf_ui_frame_hide(icon);
	}
	if (local != NULL) {
		lf_ui_manager_destroy_frame(ui, frame);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}

	state = g_new0(EffectsState, 1);
	state->w = w;
	state->blink_on = TRUE;
	g_weak_ref_init(&state->manager, NULL);
	lf_ui_win_set_state(&w->effects_state, &w->effects_state_free, state, effects_state_free);
	lf_ui_frame_set_script(frame, LF_UI_SCRIPT_ON_UPDATE, on_update, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	refresh(w);
	return frame;
}

guint
lf_ui_active_effects_get_icon_count(
	LfUiManager *ui,
	gboolean     self
){
	LfUiWindows *w;
	EffectsState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), 0);

	w = lf_ui_windows_state_peek(ui);
	state = w != NULL ? ae_state(w) : NULL;
	if (state == NULL)
		return 0;
	return self ? state->self_count : state->other_count;
}

const gchar *
lf_ui_active_effects_get_icon_name(
	LfUiManager *ui,
	guint        index
){
	LfUiWindows *w;
	EffectsState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	w = lf_ui_windows_state_peek(ui);
	state = w != NULL ? ae_state(w) : NULL;
	if (state == NULL || index >= AE_POOL || !state->icons[index].shown)
		return NULL;
	return state->icons[index].name;
}
