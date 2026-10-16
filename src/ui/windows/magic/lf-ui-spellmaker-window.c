/*
 * lf-ui-spellmaker-window.c - the spellmaker
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Daggerfall Unity's DaggerfallSpellMakerWindow and
 * DaggerfallEffectSettingsEditorWindow (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity) over the user's art,
 * with DFU's rectangles:
 *
 * - INFO01I0.IMG fills the 320x200 panel; three effect slots (3, 30 /
 *   62 / 94, 230x9; a click on a used slot asks "edit or delete"); Add
 *   effect (244, 114), Buy (244, 147), New (244, 163), Exit (244, 179);
 *   the five targets (275, 114 + 16 n) and elements (299, 114 + 16 n),
 *   the selection drawn from MASK01I0.IMG; the icon (288, 94; a click
 *   opens the picker) with next (275, 80) and previous (275, 96); the
 *   name (60, 185; a click asks for it); the player's maximum spell
 *   points (43, 149), gold (39, 158), the spell's gold (59, 167) and
 *   spell point (70, 176) costs;
 * - adding an effect picks a group, then (unless the group is a single
 *   effect without subgroup, "Regenerate") a subgroup, from the
 *   registry's templates allowed at %LF_MAGIC_STATION_SPELLMAKER; the
 *   new effect takes the first free slot and opens the settings editor;
 * - the settings editor (MASK05I0.IMG over the panel): the effect's
 *   TEXT.RSC spellmaker description (5, 19), eleven spinners (duration
 *   base / plus / per level at y 94, chance at y 114, magnitude base
 *   min / max, plus min / max and per level at y 134; up 5 units, value
 *   6, down 5), only the components the effect supports, DFU's ranges
 *   (durations 1-60, chances and magnitudes 1-100, per level 1-20; a
 *   minimum above its maximum drags the maximum along and back), the
 *   effect's spell point cost (275, 119) and Exit (281, 94);
 * - targets are restricted to what every effect allows (an empty spell
 *   allows them all), elements to what any effect allows plus magic;
 *   a disallowed choice falls back to the first allowed one;
 * - Buy (DFU BuyButton_OnMouseClick): at least one effect, enough gold
 *   (TEXT.RSC 1702), a name (1704); the gold goes, the spell joins the
 *   player's spellbook, "inscribed" (1705) shows and the maker resets.
 *
 * Costs are lf_magic_total_costs() of the spell being built with the
 * player as the caster.  The mages guild gates the window from M6;
 * until then lf_ui_windows_open() allows it with
 * `debug.spellmaker-anywhere`.  The view state lives in
 * w->spellmaker_state (SpellmakerState).  See docs/ui/magic-windows.org.
 */

#include "librefall.h"
#include "ui/windows/magic/lf-ui-magic-private.h"

#include <string.h>

/* DFU loads both with alternateAlphaIndex 12 (DaggerfallSpellMakerWindow
 * and DaggerfallEffectSettingsEditorWindow): the parchment fill of index
 * 12 is cut out and the panels' black BackgroundColor shows through */
#define SM_ART               "classic:INFO01I0.IMG?alpha=12"
#define SM_EDITOR_ART        "classic:MASK05I0.IMG?alpha=12"
#define SM_BACKDROP_ALPHA    (0.75f)
#define SM_EDITOR_BACKDROP_ALPHA (0.65f)
#define SM_SLOTS             (3)
#define SM_TARGETS           (5)
#define SM_ELEMENTS          (5)
#define SM_SPINNERS          (11)
#define SM_DEFAULT_ICON      (1)
#define SM_NAME_MAX          (24)
#define SM_TEXT_NOT_GOLD     (1702)
#define SM_TEXT_NAME         (1704)
#define SM_TEXT_INSCRIBED    (1705)
#define SM_TEXT_THREE        (1707)
#define SM_TEXT_ALTER        (1708)

/* the parts a click acts on */
enum {
	SM_SLOT = 0,                     /* .. + SM_SLOTS - 1 */
	SM_ADD = 10,
	SM_BUY,
	SM_NEW,
	SM_EXIT,
	SM_NAME,
	SM_NEXT_ICON,
	SM_PREVIOUS_ICON,
	SM_SELECT_ICON,
	SM_TARGET = 20,                  /* .. + SM_TARGETS - 1 */
	SM_ELEMENT = 30,                 /* .. + SM_ELEMENTS - 1 */
	SM_POPUP_YES = 40,
	SM_POPUP_NO,
	SM_POPUP_CANCEL,
	SM_PROMPT_OK,
	SM_PROMPT_CANCEL,
	SM_PICKER_CANCEL,
	SM_PICKER_UP,
	SM_PICKER_DOWN,
	SM_ICONS_CANCEL,
	SM_EDITOR_EXIT,
	SM_PICKER_ROW = 60,              /* .. + LF_UI_MAGIC_PICKER_ROWS - 1 */
	SM_SPIN = 100,                   /* up: SM_SPIN + 2 n, down: + 1 */
	SM_ICON_PICK = 200               /* .. + LF_UI_MAGIC_ICON_COUNT - 1 */
};

/* what the picker is picking */
enum {
	PICK_GROUP,
	PICK_SUBGROUP
};

/* what closing a popup does */
enum {
	PENDING_NONE = -1,
	PENDING_RESET = 100,             /* "inscribed": a new spell */
	PENDING_SLOT = 0                 /* edit or delete slot n */
};

/* the targets and elements in button order (DFU's) */
static const LfEffectTarget targets[SM_TARGETS] = {
	LF_EFFECT_TARGET_CASTER, LF_EFFECT_TARGET_TOUCH, LF_EFFECT_TARGET_SINGLE_AT_RANGE,
	LF_EFFECT_TARGET_AREA_AROUND_CASTER, LF_EFFECT_TARGET_AREA_AT_RANGE
};
static const gchar *const target_names[SM_TARGETS] = {
	"Caster", "Touch", "Range", "AroundCaster", "AreaAtRange"
};
static const LfEffectElement elements[SM_ELEMENTS] = {
	LF_EFFECT_ELEMENT_FIRE, LF_EFFECT_ELEMENT_COLD, LF_EFFECT_ELEMENT_POISON,
	LF_EFFECT_ELEMENT_SHOCK, LF_EFFECT_ELEMENT_MAGIC
};
static const gchar *const element_names[SM_ELEMENTS] = {
	"Fire", "Cold", "Poison", "Shock", "Magic"
};

/* the spinners: name, rectangle, range, the component they belong to */
typedef enum {
	COMPONENT_DURATION,
	COMPONENT_CHANCE,
	COMPONENT_MAGNITUDE
} Component;

static const struct {
	const gchar *name;
	gfloat       x;
	gfloat       y;
	gint         max;
	Component    component;
} spinners[SM_SPINNERS] = {
	{ "DurationBase", 64.0f, 94.0f, 60, COMPONENT_DURATION },
	{ "DurationPlus", 104.0f, 94.0f, 60, COMPONENT_DURATION },
	{ "DurationPerLevel", 160.0f, 94.0f, 20, COMPONENT_DURATION },
	{ "ChanceBase", 64.0f, 114.0f, 100, COMPONENT_CHANCE },
	{ "ChancePlus", 104.0f, 114.0f, 100, COMPONENT_CHANCE },
	{ "ChancePerLevel", 160.0f, 114.0f, 20, COMPONENT_CHANCE },
	{ "MagnitudeBaseMin", 64.0f, 134.0f, 100, COMPONENT_MAGNITUDE },
	{ "MagnitudeBaseMax", 104.0f, 134.0f, 100, COMPONENT_MAGNITUDE },
	{ "MagnitudePlusMin", 144.0f, 134.0f, 100, COMPONENT_MAGNITUDE },
	{ "MagnitudePlusMax", 184.0f, 134.0f, 100, COMPONENT_MAGNITUDE },
	{ "MagnitudePerLevel", 235.0f, 134.0f, 20, COMPONENT_MAGNITUDE }
};

/* the window's view state (w->spellmaker_state) */
typedef struct {
	LfEffectEntry    *slots[SM_SLOTS];  /* owned; NULL: free */
	guint             allowed_targets;
	guint             allowed_elements;
	LfEffectTarget    target;
	LfEffectElement   element;
	gint              icon;
	gchar            *name;
	gint              gold_cost;
	gint              point_cost;
	gint              edit_slot;        /* the slot the editor shows, -1 */
	gboolean          editor_open;
	gboolean          icons_open;
	GPtrArray        *subgroups;        /* LfEffect (ref) of the subgroup picker */
	LfUiMagicPicker   picker;
	LfUiMagicPopup    popup;
	LfUiMagicPrompt   prompt;
} SpellmakerState;

static void
clear_slots(SpellmakerState *state)
{
	guint i;

	for (i = 0; i < SM_SLOTS; i++)
		g_clear_pointer(&state->slots[i], lf_effect_entry_free);
}

static void
spellmaker_state_free(gpointer data)
{
	SpellmakerState *state;

	state = (SpellmakerState *)data;
	clear_slots(state);
	g_free(state->name);
	g_clear_pointer(&state->subgroups, g_ptr_array_unref);
	lf_ui_magic_picker_clear(&state->picker);
	lf_ui_magic_popup_clear(&state->popup);
	lf_ui_magic_prompt_clear(&state->prompt);
	g_free(state);
}

static SpellmakerState *
sm_state(LfUiWindows *w)
{
	return (SpellmakerState *)w->spellmaker_state;
}

static LfUiMagicPrompt *
sm_prompt(LfUiWindows *w)
{
	return sm_state(w) != NULL ? &sm_state(w)->prompt : NULL;
}

/* --- the spell being made --- */

/* the settings field a spinner edits */
static gint *
spinner_field(
	LfEffectSettings *settings,
	guint             spinner
){
	switch (spinner) {
	case 0:  return &settings->duration_base;
	case 1:  return &settings->duration_plus;
	case 2:  return &settings->duration_per_level;
	case 3:  return &settings->chance_base;
	case 4:  return &settings->chance_plus;
	case 5:  return &settings->chance_per_level;
	case 6:  return &settings->magnitude_base_min;
	case 7:  return &settings->magnitude_base_max;
	case 8:  return &settings->magnitude_plus_min;
	case 9:  return &settings->magnitude_plus_max;
	default: return &settings->magnitude_per_level;
	}
}

static gint
first_free_slot(SpellmakerState *state)
{
	guint i;

	for (i = 0; i < SM_SLOTS; i++)
		if (state->slots[i] == NULL)
			return (gint)i;
	return -1;
}

static guint
used_slots(SpellmakerState *state)
{
	guint i;
	guint count;

	count = 0;
	for (i = 0; i < SM_SLOTS; i++)
		if (state->slots[i] != NULL)
			count++;
	return count;
}

/* the spell as bundle settings (effects in slot order) */
static LfEffectBundleSettings *
build_spell(SpellmakerState *state)
{
	LfEffectBundleSettings *spell;
	guint i;

	spell = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_SPELL, state->target, state->element);
	lf_effect_bundle_settings_set_name(spell, state->name);
	spell->icon_index = state->icon;
	for (i = 0; i < SM_SLOTS; i++)
		if (state->slots[i] != NULL)
			lf_effect_bundle_settings_add_effect(spell, state->slots[i]->key,
			                                     &state->slots[i]->settings);
	return spell;
}

/* UpdateSpellCosts: nothing costs anything without effects */
static void
update_costs(
	SpellmakerState  *state,
	LfUiMagicContext *ctx
){
	g_autoptr(LfEffectBundleSettings) spell = NULL;

	state->gold_cost = 0;
	state->point_cost = 0;
	if (used_slots(state) == 0 || ctx->registry == NULL)
		return;
	spell = build_spell(state);
	lf_magic_total_costs(ctx->registry, spell, LF_ENTITY(ctx->player), &state->gold_cost,
	                     &state->point_cost);
}

/* SelectFirstAllowedTargetType / SelectFirstAllowedElementType */
static void
enforce_selection(SpellmakerState *state)
{
	guint i;

	if ((state->allowed_targets & (guint)state->target) == 0) {
		for (i = 0; i < SM_TARGETS; i++) {
			if ((state->allowed_targets & (guint)targets[i]) != 0) {
				state->target = targets[i];
				break;
			}
		}
	}
	if ((state->allowed_elements & (guint)state->element) == 0) {
		for (i = 0; i < SM_ELEMENTS; i++) {
			if ((state->allowed_elements & (guint)elements[i]) != 0) {
				state->element = elements[i];
				break;
			}
		}
	}
}

/*
 * update_allowed:
 * UpdateAllowedButtons: no effects: every target, magic only, caster
 * and magic selected; otherwise the least permissive targets and the
 * most permissive elements (magic always allowed).
 */
static void
update_allowed(
	SpellmakerState  *state,
	LfUiMagicContext *ctx
){
	guint i;

	if (used_slots(state) == 0) {
		state->allowed_targets = LF_EFFECT_TARGETS_ALL;
		state->allowed_elements = LF_EFFECT_ELEMENT_MAGIC;
		state->target = LF_EFFECT_TARGET_CASTER;
		state->element = LF_EFFECT_ELEMENT_MAGIC;
		return;
	}
	state->allowed_targets = LF_EFFECT_TARGETS_ALL;
	state->allowed_elements = LF_EFFECT_ELEMENT_MAGIC;
	for (i = 0; i < SM_SLOTS; i++) {
		LfEffect *template;

		if (state->slots[i] == NULL || ctx->registry == NULL)
			continue;
		template = lf_effect_registry_get_template(ctx->registry, state->slots[i]->key);
		if (template == NULL)
			continue;
		state->allowed_targets &= lf_effect_get_properties(template)->allowed_targets;
		state->allowed_elements |= lf_effect_get_properties(template)->allowed_elements;
	}
	enforce_selection(state);
}

/* SetDefaults: an empty spell */
static void
set_defaults(SpellmakerState *state)
{
	clear_slots(state);
	state->allowed_targets = LF_EFFECT_TARGETS_ALL;
	state->allowed_elements = LF_EFFECT_ELEMENT_MAGIC;
	state->target = LF_EFFECT_TARGET_CASTER;
	state->element = LF_EFFECT_ELEMENT_MAGIC;
	state->icon = SM_DEFAULT_ICON;
	g_clear_pointer(&state->name, g_free);
	state->gold_cost = 0;
	state->point_cost = 0;
	state->edit_slot = -1;
	state->editor_open = FALSE;
	state->icons_open = FALSE;
	g_clear_pointer(&state->subgroups, g_ptr_array_unref);
	lf_ui_magic_picker_close(&state->picker);
	lf_ui_magic_popup_close(&state->popup);
}

/* the template behind a slot */
static LfEffect *
slot_template(
	SpellmakerState  *state,
	LfUiMagicContext *ctx,
	gint              slot
){
	if (slot < 0 || slot >= SM_SLOTS || state->slots[slot] == NULL || ctx->registry == NULL)
		return NULL;
	return lf_effect_registry_get_template(ctx->registry, state->slots[slot]->key);
}

/* --- showing --- */

static void
show_editor(
	LfUiWindows      *w,
	SpellmakerState  *state,
	LfUiMagicContext *ctx
){
	g_autoptr(LfEffect) effect = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *wrapped = NULL;
	g_autofree gchar *cost = NULL;
	const LfEffectProperties *props;
	LfEffectEntry *entry;
	gint gold;
	gint points;
	guint i;

	entry = state->editor_open && state->edit_slot >= 0 ? state->slots[state->edit_slot] : NULL;
	lf_ui_win_set_shown(w, "SpellmakerWindowEditor", entry != NULL);
	if (entry == NULL || ctx->registry == NULL)
		return;
	effect = lf_effect_registry_instantiate(ctx->registry, entry->key, &entry->settings);
	if (effect == NULL)
		return;
	props = lf_effect_get_properties(effect);

	/* the description with the settings' macros */
	text = lf_ui_magic_effect_text(w, effect, &entry->settings, TRUE);
	wrapped = lf_ui_win_wrap(w, text, 306.0f);
	lf_ui_win_set_text(w, "SpellmakerWindowEditorDescription", wrapped);

	/* InitControlState: only the supported components */
	for (i = 0; i < SM_SPINNERS; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *value_name = NULL;
		g_autofree gchar *value = NULL;
		gboolean supported;

		switch (spinners[i].component) {
		case COMPONENT_DURATION:
			supported = props->support_duration;
			break;
		case COMPONENT_CHANCE:
			supported = props->support_chance;
			break;
		case COMPONENT_MAGNITUDE:
		default:
			supported = props->support_magnitude;
			break;
		}
		name = g_strdup_printf("SpellmakerWindowEditor%s", spinners[i].name);
		value_name = g_strdup_printf("SpellmakerWindowEditor%sValue", spinners[i].name);
		value = g_strdup_printf("%d", *spinner_field(&entry->settings, i));
		lf_ui_win_set_shown(w, name, supported);
		lf_ui_win_set_text(w, value_name, value);
	}

	/* UpdateCosts: this effect's spell point cost */
	gold = 0;
	points = 0;
	lf_magic_effect_costs(props, &entry->settings, LF_ENTITY(ctx->player), &gold, &points);
	cost = g_strdup_printf("%d", points);
	lf_ui_win_set_text(w, "SpellmakerWindowEditorCost", cost);
}

/*
 * refresh:
 * Slots, target and element selections, icon, name, the status labels
 * and the overlays.
 */
static void
refresh(LfUiWindows *w)
{
	g_auto(LfUiMagicContext) ctx = { NULL, NULL, NULL, NULL, NULL, NULL };
	g_autofree gchar *icon = NULL;
	g_autofree gchar *max_points = NULL;
	g_autofree gchar *gold = NULL;
	g_autofree gchar *gold_cost = NULL;
	g_autofree gchar *point_cost = NULL;
	SpellmakerState *state;
	gboolean have;
	guint i;

	state = sm_state(w);
	if (state == NULL)
		return;
	have = lf_ui_magic_context(w, &ctx);
	if (have)
		update_costs(state, &ctx);

	/* effect slots: the effect's display name */
	for (i = 0; i < SM_SLOTS; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *display = NULL;
		LfEffect *template;

		name = g_strdup_printf("SpellmakerWindowEffect%u", i);
		template = have ? slot_template(state, &ctx, (gint)i) : NULL;
		if (template != NULL)
			display = lf_effect_get_display_name(template);
		else if (state->slots[i] != NULL)
			display = g_strdup(state->slots[i]->key);
		lf_ui_magic_set_button_text(w, name, display);
	}

	/* the gold selection marks */
	for (i = 0; i < SM_TARGETS; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *source = NULL;

		name = g_strdup_printf("SpellmakerWindowTarget%sSelected", target_names[i]);
		source = lf_ui_magic_target_source(targets[i], TRUE);
		lf_ui_win_set_source(w, name, source);
		lf_ui_win_set_shown(w, name, state->target == targets[i]);
	}
	for (i = 0; i < SM_ELEMENTS; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *source = NULL;

		name = g_strdup_printf("SpellmakerWindowElement%sSelected", element_names[i]);
		source = lf_ui_magic_element_source(elements[i], TRUE);
		lf_ui_win_set_source(w, name, source);
		lf_ui_win_set_shown(w, name, state->element == elements[i]);
	}

	icon = lf_ui_magic_icon_source(w, state->icon);
	lf_ui_win_set_source(w, "SpellmakerWindowIconArt", icon);
	lf_ui_win_set_text(w, "SpellmakerWindowName", state->name);

	/* SetStatusLabels */
	if (have) {
		max_points = g_strdup_printf("%d", lf_entity_get_max_magicka(LF_ENTITY(ctx.player)));
		gold = lf_ui_magic_gold_text(&ctx);
	}
	gold_cost = g_strdup_printf("%d", state->gold_cost);
	point_cost = g_strdup_printf("%d", state->point_cost);
	lf_ui_win_set_text(w, "SpellmakerWindowMaxSpellPoints", max_points);
	lf_ui_win_set_text(w, "SpellmakerWindowGold", gold);
	lf_ui_win_set_text(w, "SpellmakerWindowGoldCost", gold_cost);
	lf_ui_win_set_text(w, "SpellmakerWindowSpellPointCost", point_cost);

	if (have)
		show_editor(w, state, &ctx);
	else
		lf_ui_win_set_shown(w, "SpellmakerWindowEditor", FALSE);
	lf_ui_magic_picker_show(w, &state->picker);
	lf_ui_magic_icon_picker_show(w, "SpellmakerWindow", state->icons_open);
	lf_ui_magic_prompt_show(w, &state->prompt);
	lf_ui_magic_popup_show(w, &state->popup);
}

/* --- actions --- */

/* AddAndEditSlot: the template fills the first free slot, the editor opens */
static void
add_and_edit(
	SpellmakerState  *state,
	LfUiMagicContext *ctx,
	LfEffect         *template
){
	LfEffectSettings settings;
	gint slot;

	slot = first_free_slot(state);
	if (slot < 0 || template == NULL)
		return;
	lf_effect_settings_init_default(&settings);
	state->slots[slot] = lf_effect_entry_new(lf_effect_get_key(template), &settings);
	state->edit_slot = slot;
	state->editor_open = TRUE;
	update_allowed(state, ctx);
}

/* AddEffectButton_OnMouseClick: a free slot, then the group picker */
static void
add_effect(
	LfUiWindows      *w,
	SpellmakerState  *state,
	LfUiMagicContext *ctx
){
	g_auto(GStrv) groups = NULL;
	guint i;

	if (first_free_slot(state) < 0) {
		g_autofree gchar *text = NULL;

		text = lf_ui_magic_text_record(w, SM_TEXT_THREE,
		                               "A spell may have no more than three effects.");
		lf_ui_magic_popup_message(&state->popup, text, PENDING_NONE);
		return;
	}
	lf_ui_magic_picker_open(&state->picker, PICK_GROUP, "Effect");
	if (ctx->registry == NULL)
		return;
	groups = lf_effect_registry_get_group_names(ctx->registry, LF_MAGIC_STATION_SPELLMAKER);
	for (i = 0; groups != NULL && groups[i] != NULL; i++)
		lf_ui_magic_list_add(&state->picker.list, groups[i], FALSE);
	lf_ui_magic_list_select(&state->picker.list, groups != NULL && groups[0] != NULL ? 0 : -1);
}

/*
 * pick_group:
 * AddEffectGroupListBox_OnUseSelectedItem: a group of one effect
 * without subgroup goes straight to the editor; otherwise the subgroups
 * (sorted by the registry) are offered.
 */
static void
pick_group(
	SpellmakerState  *state,
	LfUiMagicContext *ctx,
	const gchar      *group
){
	g_autoptr(GPtrArray) templates = NULL;
	guint i;

	templates = lf_effect_registry_get_templates_in_group(ctx->registry, group,
	                                                      LF_MAGIC_STATION_SPELLMAKER);
	if (templates == NULL || templates->len == 0) {
		lf_ui_magic_picker_close(&state->picker);
		return;
	}
	if (templates->len == 1) {
		LfEffect *only;
		const gchar *subgroup;

		only = (LfEffect *)g_ptr_array_index(templates, 0);
		subgroup = lf_effect_get_properties(only)->subgroup_name;
		if (subgroup == NULL || subgroup[0] == '\0') {
			lf_ui_magic_picker_close(&state->picker);
			add_and_edit(state, ctx, only);
			return;
		}
	}

	g_clear_pointer(&state->subgroups, g_ptr_array_unref);
	state->subgroups = g_ptr_array_new_with_free_func(g_object_unref);
	lf_ui_magic_picker_open(&state->picker, PICK_SUBGROUP, group);
	for (i = 0; i < templates->len; i++) {
		LfEffect *template;
		const gchar *subgroup;

		template = (LfEffect *)g_ptr_array_index(templates, i);
		subgroup = lf_effect_get_properties(template)->subgroup_name;
		g_ptr_array_add(state->subgroups, g_object_ref(template));
		lf_ui_magic_list_add(&state->picker.list, subgroup != NULL ? subgroup : "", FALSE);
	}
	lf_ui_magic_list_select(&state->picker.list, 0);
}

static void
picker_row(
	SpellmakerState  *state,
	LfUiMagicContext *ctx,
	gint              row
){
	gint index;

	index = lf_ui_magic_list_row_index(&state->picker.list, row);
	if (index < 0 || ctx->registry == NULL)
		return;
	if (state->picker.purpose == PICK_GROUP) {
		g_autofree gchar *group = NULL;

		group = g_strdup(lf_ui_magic_list_label(&state->picker.list, (guint)index));
		pick_group(state, ctx, group);
	} else if (state->subgroups != NULL && (guint)index < state->subgroups->len) {
		g_autoptr(LfEffect) template = NULL;

		template = (LfEffect *)g_object_ref(g_ptr_array_index(state->subgroups, (guint)index));
		lf_ui_magic_picker_close(&state->picker);
		g_clear_pointer(&state->subgroups, g_ptr_array_unref);
		add_and_edit(state, ctx, template);
	}
}

/*
 * spin:
 * UpDownSpinner within its range; the magnitude minimums and maximums
 * drag each other along (MagnitudeBaseMinSpinner_OnValueChanged ...).
 */
static void
spin(
	SpellmakerState *state,
	guint            spinner,
	gint             delta
){
	LfEffectEntry *entry;
	gint *field;

	if (!state->editor_open || state->edit_slot < 0 || state->slots[state->edit_slot] == NULL)
		return;
	entry = state->slots[state->edit_slot];
	field = spinner_field(&entry->settings, spinner);
	*field = CLAMP(*field + delta, 1, spinners[spinner].max);

	switch (spinner) {
	case 6:
		if (entry->settings.magnitude_base_min > entry->settings.magnitude_base_max)
			entry->settings.magnitude_base_max = entry->settings.magnitude_base_min;
		break;
	case 7:
		if (entry->settings.magnitude_base_max < entry->settings.magnitude_base_min)
			entry->settings.magnitude_base_min = entry->settings.magnitude_base_max;
		break;
	case 8:
		if (entry->settings.magnitude_plus_min > entry->settings.magnitude_plus_max)
			entry->settings.magnitude_plus_max = entry->settings.magnitude_plus_min;
		break;
	case 9:
		if (entry->settings.magnitude_plus_max < entry->settings.magnitude_plus_min)
			entry->settings.magnitude_plus_min = entry->settings.magnitude_plus_max;
		break;
	default:
		break;
	}
}

/* BuyButton_OnMouseClick */
static void
buy(
	LfUiWindows      *w,
	SpellmakerState  *state,
	LfUiMagicContext *ctx
){
	g_autoptr(LfEffectBundleSettings) spell = NULL;
	g_autofree gchar *text = NULL;
	gint gold;

	if (used_slots(state) == 0) {
		lf_ui_magic_popup_message(&state->popup, "The spell has no effects.", PENDING_NONE);
		return;
	}
	gold = lf_entity_get_gold(LF_ENTITY(ctx->player));
	if (gold < state->gold_cost) {
		text = lf_ui_magic_text_record(w, SM_TEXT_NOT_GOLD, "You do not have enough gold.");
		lf_ui_magic_popup_message(&state->popup, text, PENDING_NONE);
		return;
	}
	if (state->name == NULL || state->name[0] == '\0') {
		text = lf_ui_magic_text_record(w, SM_TEXT_NAME, "You must name the spell.");
		lf_ui_magic_popup_message(&state->popup, text, PENDING_NONE);
		return;
	}
	if (ctx->spellbook == NULL)
		return;

	lf_entity_set_gold(LF_ENTITY(ctx->player), gold - state->gold_cost);
	spell = build_spell(state);
	lf_spellbook_add_spell(ctx->spellbook, spell);
	text = lf_ui_magic_text_record(w, SM_TEXT_INSCRIBED, "The spell has been inscribed.");
	lf_ui_magic_popup_message(&state->popup, text, PENDING_RESET);
}

/* the popup's answers: edit / delete a slot, the reset after buying */
static void
popup_answer(
	SpellmakerState  *state,
	LfUiMagicContext *ctx,
	gint              id
){
	gint pending;
	gboolean question;

	pending = state->popup.pending;
	question = state->popup.kind == LF_UI_MAGIC_POPUP_QUESTION;
	lf_ui_magic_popup_close(&state->popup);
	if (!question) {
		if (pending == PENDING_RESET)
			set_defaults(state);
		return;
	}
	if (pending < PENDING_SLOT || pending >= SM_SLOTS || state->slots[pending] == NULL)
		return;
	if (id == SM_POPUP_YES) {
		/* EditButton_OnMouseClick */
		state->edit_slot = pending;
		state->editor_open = TRUE;
	} else if (id == SM_POPUP_NO) {
		/* DeleteButton_OnMouseClick */
		g_clear_pointer(&state->slots[pending], lf_effect_entry_free);
		update_allowed(state, ctx);
	}
}

static void
spellmaker_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	g_auto(LfUiMagicContext) ctx = { NULL, NULL, NULL, NULL, NULL, NULL };
	SpellmakerState *state;

	(void)args;
	state = sm_state(w);
	if (state == NULL)
		return;
	if (!lf_ui_magic_context(w, &ctx)) {
		if (id == SM_EXIT)
			lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_SPELLMAKER);
		return;
	}

	/* the overlays are modal, topmost first */
	if (lf_ui_magic_popup_is_open(&state->popup)) {
		if (id == SM_POPUP_YES || id == SM_POPUP_NO || id == SM_POPUP_CANCEL)
			popup_answer(state, &ctx, id);
	} else if (state->prompt.open) {
		if (id == SM_PROMPT_OK) {
			const gchar *name;

			name = lf_ui_magic_prompt_text(&state->prompt);
			if (name[0] != '\0') {
				g_free(state->name);
				state->name = g_strdup(name);
			}
			lf_ui_magic_prompt_close(w, &state->prompt);
		} else if (id == SM_PROMPT_CANCEL) {
			lf_ui_magic_prompt_close(w, &state->prompt);
		}
	} else if (state->icons_open) {
		if (id >= SM_ICON_PICK && id < SM_ICON_PICK + LF_UI_MAGIC_ICON_COUNT) {
			state->icon = id - SM_ICON_PICK;
			state->icons_open = FALSE;
		} else if (id == SM_ICONS_CANCEL) {
			state->icons_open = FALSE;
		}
	} else if (state->picker.open) {
		if (id >= SM_PICKER_ROW && id < SM_PICKER_ROW + LF_UI_MAGIC_PICKER_ROWS)
			picker_row(state, &ctx, id - SM_PICKER_ROW);
		else if (id == SM_PICKER_UP)
			lf_ui_magic_list_scroll(&state->picker.list, -1);
		else if (id == SM_PICKER_DOWN)
			lf_ui_magic_list_scroll(&state->picker.list, 1);
		else if (id == SM_PICKER_CANCEL) {
			lf_ui_magic_picker_close(&state->picker);
			g_clear_pointer(&state->subgroups, g_ptr_array_unref);
		}
	} else if (state->editor_open) {
		if (id >= SM_SPIN && id < SM_SPIN + 2 * SM_SPINNERS)
			spin(state, (guint)(id - SM_SPIN) / 2, (id - SM_SPIN) % 2 == 0 ? 1 : -1);
		else if (id == SM_EDITOR_EXIT) {
			state->editor_open = FALSE;
			state->edit_slot = -1;
		}
	} else if (id >= SM_SLOT && id < SM_SLOT + SM_SLOTS) {
		/* EditOrDeleteSlot */
		if (state->slots[id - SM_SLOT] != NULL) {
			g_autofree gchar *text = NULL;

			text = lf_ui_magic_text_record(w, SM_TEXT_ALTER, "Edit or delete this effect?");
			lf_ui_magic_popup_question(&state->popup, text, "Edit", "Delete",
			                           PENDING_SLOT + (id - SM_SLOT));
		}
	} else if (id >= SM_TARGET && id < SM_TARGET + SM_TARGETS) {
		/* SetSpellTarget: a disallowed target is ignored */
		if ((state->allowed_targets & (guint)targets[id - SM_TARGET]) != 0)
			state->target = targets[id - SM_TARGET];
	} else if (id >= SM_ELEMENT && id < SM_ELEMENT + SM_ELEMENTS) {
		if ((state->allowed_elements & (guint)elements[id - SM_ELEMENT]) != 0)
			state->element = elements[id - SM_ELEMENT];
	} else {
		switch (id) {
		case SM_ADD:
			add_effect(w, state, &ctx);
			break;
		case SM_BUY:
			buy(w, state, &ctx);
			break;
		case SM_NEW:
			set_defaults(state);
			break;
		case SM_EXIT:
			lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_SPELLMAKER);
			return;
		case SM_NAME:
			lf_ui_magic_prompt_open(w, &state->prompt, "Enter the spell name:", state->name);
			break;
		case SM_NEXT_ICON:
			state->icon = (state->icon + 1) % lf_ui_magic_icon_count(w);
			break;
		case SM_PREVIOUS_ICON:
			state->icon = state->icon > 0 ? state->icon - 1 : lf_ui_magic_icon_count(w) - 1;
			break;
		case SM_SELECT_ICON:
			state->icons_open = TRUE;
			break;
		default:
			break;
		}
	}
	if (lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_SPELLMAKER))
		refresh(w);
}

/* --- scripts --- */

/* OnShow (DFU OnPush): an empty spell */
static void
on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	SpellmakerState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = sm_state(w);
	if (state != NULL) {
		set_defaults(state);
		lf_ui_magic_prompt_close(w, &state->prompt);
		refresh(w);
	}
	lf_ui_windows_state_unref(w);
}

static void
on_hide(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	SpellmakerState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = sm_state(w);
	if (state != NULL)
		lf_ui_magic_prompt_close(w, &state->prompt);
	lf_ui_windows_state_unref(w);
}

/* --- building --- */

/* the settings editor over the panel */
static void
build_editor(
	LfUiWindows  *w,
	LfUiFrame    *panel,
	GError      **error
){
	LfUiFrame *editor;
	guint i;

	editor = lf_ui_magic_texture(w, panel, "SpellmakerWindowEditor", 0.0f, 0.0f,
	                             LF_UI_WIN_NATIVE_W, LF_UI_WIN_NATIVE_H, SM_EDITOR_ART, error);
	if (editor == NULL)
		return;
	lf_ui_texture_set_backdrop(LF_UI_TEXTURE(editor), 0.0f, 0.0f, 0.0f, SM_EDITOR_BACKDROP_ALPHA);
	lf_ui_frame_set_level(editor, lf_ui_frame_get_level(panel) + LF_UI_MAGIC_LEVEL_OVERLAY - 5);
	lf_ui_frame_set_mouse_enabled(editor, TRUE);
	lf_ui_frame_hide(editor);

	lf_ui_magic_label(w, editor, "SpellmakerWindowEditorDescription", 5.0f, 19.0f,
	                  LF_UI_JUSTIFY_LEFT, error);

	/* UpDownSpinner: up (0, 0, 24, 5), value (0, 5, 24, 6), down (0, 11, 24, 5) */
	for (i = 0; i < SM_SPINNERS; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *up = NULL;
		g_autofree gchar *down = NULL;
		g_autofree gchar *value = NULL;
		LfUiFrame *spinner;

		name = g_strdup_printf("SpellmakerWindowEditor%s", spinners[i].name);
		up = g_strdup_printf("SpellmakerWindowEditor%sUp", spinners[i].name);
		down = g_strdup_printf("SpellmakerWindowEditor%sDown", spinners[i].name);
		value = g_strdup_printf("SpellmakerWindowEditor%sValue", spinners[i].name);
		spinner = lf_ui_win_make(w, "Frame", name, editor, error);
		if (spinner == NULL)
			return;
		lf_ui_win_place(spinner, spinners[i].x, spinners[i].y, 24.0f, 16.0f);
		lf_ui_magic_button(w, spinner, up, 0.0f, 0.0f, 24.0f, 5.0f, spellmaker_action,
		                   SM_SPIN + 2 * (gint)i, error);
		lf_ui_magic_label(w, spinner, value, 12.0f, 5.0f, LF_UI_JUSTIFY_CENTER, error);
		lf_ui_magic_button(w, spinner, down, 0.0f, 11.0f, 24.0f, 5.0f, spellmaker_action,
		                   SM_SPIN + 2 * (gint)i + 1, error);
	}
	lf_ui_magic_label(w, editor, "SpellmakerWindowEditorCost", 275.0f, 119.0f,
	                  LF_UI_JUSTIFY_LEFT, error);
	lf_ui_magic_button(w, editor, "SpellmakerWindowEditorExit", 281.0f, 94.0f, 24.0f, 16.0f,
	                   spellmaker_action, SM_EDITOR_EXIT, error);
}

/*
 * lf_ui_spellmaker_window_create:
 * SpellmakerWindow (dimmed) > SpellmakerWindowPanel (320x200) >
 * SpellmakerWindowBackground (INFO01I0.IMG) and the controls; the
 * settings editor, the pickers, the prompt and the popup above.
 */
LfUiFrame *
lf_ui_spellmaker_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *background;
	LfUiFrame *button;
	SpellmakerState *state;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_SPELLMAKER_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already",
		            LF_UI_SPELLMAKER_WINDOW_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);

	state = g_new0(SpellmakerState, 1);
	lf_ui_magic_picker_init(&state->picker, "SpellmakerWindowPicker");
	lf_ui_magic_popup_init(&state->popup, "SpellmakerWindow");
	lf_ui_magic_prompt_init(&state->prompt, "SpellmakerWindow", SM_NAME_MAX);
	set_defaults(state);
	lf_ui_win_set_state(&w->spellmaker_state, &w->spellmaker_state_free, state,
	                    spellmaker_state_free);

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_SPELLMAKER_WINDOW_NAME, 0.5f, &panel, &local);
	background = lf_ui_magic_texture(w, panel, "SpellmakerWindowBackground", 0.0f, 0.0f,
	                                 LF_UI_WIN_NATIVE_W, LF_UI_WIN_NATIVE_H, SM_ART, &local);
	if (background != NULL)
		lf_ui_texture_set_backdrop(LF_UI_TEXTURE(background), 0.0f, 0.0f, 0.0f,
		                           SM_BACKDROP_ALPHA);

	/* effect slots: the display name centred, large font in classic */
	for (i = 0; i < SM_SLOTS; i++) {
		g_autofree gchar *name = NULL;

		name = g_strdup_printf("SpellmakerWindowEffect%u", i);
		button = lf_ui_magic_button(w, background, name, 3.0f, 30.0f + 32.0f * (gfloat)i, 230.0f,
		                            9.0f, spellmaker_action, SM_SLOT + (gint)i, &local);
		if (button != NULL && lf_ui_button_get_font_string(LF_UI_BUTTON(button)) != NULL) {
			LfUiFontString *label;

			label = lf_ui_button_get_font_string(LF_UI_BUTTON(button));
			lf_ui_frame_clear_all_points(LF_UI_FRAME(label));
			lf_ui_frame_set_point(LF_UI_FRAME(label), LF_UI_POINT_CENTER, NULL,
			                      LF_UI_POINT_CENTER, 0.0f, 0.0f);
			lf_ui_font_string_set_justify(label, LF_UI_JUSTIFY_CENTER);
		}
	}

	/* the command buttons */
	lf_ui_magic_button(w, background, "SpellmakerWindowAddEffect", 244.0f, 114.0f, 28.0f, 28.0f,
	                   spellmaker_action, SM_ADD, &local);
	lf_ui_magic_button(w, background, "SpellmakerWindowBuy", 244.0f, 147.0f, 24.0f, 16.0f,
	                   spellmaker_action, SM_BUY, &local);
	lf_ui_magic_button(w, background, "SpellmakerWindowNew", 244.0f, 163.0f, 24.0f, 16.0f,
	                   spellmaker_action, SM_NEW, &local);
	lf_ui_magic_button(w, background, "SpellmakerWindowExit", 244.0f, 179.0f, 24.0f, 16.0f,
	                   spellmaker_action, SM_EXIT, &local);

	/* targets and elements with their gold selection marks */
	for (i = 0; i < SM_TARGETS; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *selected = NULL;

		name = g_strdup_printf("SpellmakerWindowTarget%s", target_names[i]);
		selected = g_strdup_printf("SpellmakerWindowTarget%sSelected", target_names[i]);
		button = lf_ui_magic_button(w, background, name, 275.0f, 114.0f + 16.0f * (gfloat)i,
		                            24.0f, 16.0f, spellmaker_action, SM_TARGET + (gint)i, &local);
		lf_ui_magic_texture(w, button, selected, 0.0f, 0.0f, 24.0f, 16.0f, NULL, &local);
	}
	for (i = 0; i < SM_ELEMENTS; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *selected = NULL;

		name = g_strdup_printf("SpellmakerWindowElement%s", element_names[i]);
		selected = g_strdup_printf("SpellmakerWindowElement%sSelected", element_names[i]);
		button = lf_ui_magic_button(w, background, name, 299.0f, 114.0f + 16.0f * (gfloat)i,
		                            16.0f, 16.0f, spellmaker_action, SM_ELEMENT + (gint)i,
		                            &local);
		lf_ui_magic_texture(w, button, selected, 0.0f, 0.0f, 16.0f, 16.0f, NULL, &local);
	}

	/* the icon */
	lf_ui_magic_button(w, background, "SpellmakerWindowNextIcon", 275.0f, 80.0f, 9.0f, 16.0f,
	                   spellmaker_action, SM_NEXT_ICON, &local);
	lf_ui_magic_button(w, background, "SpellmakerWindowPreviousIcon", 275.0f, 96.0f, 9.0f, 16.0f,
	                   spellmaker_action, SM_PREVIOUS_ICON, &local);
	button = lf_ui_magic_button(w, background, "SpellmakerWindowIcon", 288.0f, 94.0f, 16.0f,
	                            16.0f, spellmaker_action, SM_SELECT_ICON, &local);
	lf_ui_magic_texture(w, button, "SpellmakerWindowIconArt", 0.0f, 0.0f, 16.0f, 16.0f, NULL,
	                    &local);

	/* the name and the status labels */
	lf_ui_magic_label(w, background, "SpellmakerWindowName", 60.0f, 185.0f, LF_UI_JUSTIFY_LEFT,
	                  &local);
	lf_ui_magic_button(w, background, "SpellmakerWindowNameButton", 59.0f, 184.0f, 142.0f, 7.0f,
	                   spellmaker_action, SM_NAME, &local);
	lf_ui_magic_label(w, background, "SpellmakerWindowMaxSpellPoints", 43.0f, 149.0f,
	                  LF_UI_JUSTIFY_LEFT, &local);
	lf_ui_magic_label(w, background, "SpellmakerWindowGold", 39.0f, 158.0f, LF_UI_JUSTIFY_LEFT,
	                  &local);
	lf_ui_magic_label(w, background, "SpellmakerWindowGoldCost", 59.0f, 167.0f,
	                  LF_UI_JUSTIFY_LEFT, &local);
	lf_ui_magic_label(w, background, "SpellmakerWindowSpellPointCost", 70.0f, 176.0f,
	                  LF_UI_JUSTIFY_LEFT, &local);

	/* the overlays: editor, pickers, prompt, popup */
	if (panel != NULL)
		build_editor(w, panel, &local);
	lf_ui_magic_picker_build(w, panel, &state->picker, spellmaker_action, SM_PICKER_ROW,
	                         SM_PICKER_CANCEL, SM_PICKER_UP, &local);
	lf_ui_magic_icon_picker_build(w, panel, "SpellmakerWindow", spellmaker_action, SM_ICON_PICK,
	                              SM_ICONS_CANCEL, &local);
	lf_ui_magic_prompt_build(w, panel, &state->prompt, sm_prompt, spellmaker_action,
	                         SM_PROMPT_OK, SM_PROMPT_CANCEL, &local);
	lf_ui_magic_popup_build(w, panel, &state->popup, spellmaker_action, SM_POPUP_YES,
	                        SM_POPUP_NO, SM_POPUP_CANCEL, &local);

	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_SPELLMAKER_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}

	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_HIDE, on_hide, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	refresh(w);
	return root;
}
