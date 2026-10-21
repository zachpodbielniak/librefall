/*
 * lf-ui-guild-window.c - the guild service popup
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U6.2 (m6-society).  Ports Daggerfall Unity's
 * DaggerfallGuildServicePopupWindow (join, talk, the member's service,
 * exit; OnPush's rank check and free healing), its service windows
 * DaggerfallGuildServiceTraining, DaggerfallGuildServiceDonation and
 * DaggerfallGuildServiceCureDisease, the summoning of
 * DaggerfallQuestPopupWindow, DaggerfallWitchesCovenPopupWindow (talk,
 * summon, quests) and DaggerfallTeleportPopUp (MIT License, Copyright
 * (C) 2009-2023 Daggerfall Workshop) over the user's art: GILD00I0.IMG
 * (with "join guild"), GILD01I0.IMG (members), DAED00I0.IMG (covens).
 *
 * Every rule is #LfGuildManager's (and #LfEconomy's for training): the
 * window only asks and shows.  Its own parts stand in for the classic
 * message boxes, list picker and input box so a whole service runs in
 * the window: GuildServicesWindowMessage (text lines, Yes / No or a
 * click to close), GuildServicesWindowList (rows to pick, scrolling)
 * and GuildServicesWindowPrompt (typed gold or a destination).  The
 * crafting stations open through the window's grant
 * (lf_ui_guild_window_grants_station()).  The view state lives in
 * w->guild_state (GuildState).  See docs/society/windows.org.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"
#include "ui/windows/guild/lf-ui-guild-window-private.h"
#include "society/lf-society-private.h"
#include "society/lf-guild-private.h"

#include <stdlib.h>
#include <string.h>

/* the Daedra prince whose quest is @quest (the special lane's table) */
static const LfDaedra *
daedra_of_quest(const gchar *quest)
{
	guint i;

	for (i = 0; i < lf_daedra_get_count(); i++) {
		const LfDaedra *daedra;

		daedra = lf_daedra_get(i);
		if (daedra != NULL && daedra->quest != NULL && g_ascii_strcasecmp(daedra->quest, quest) == 0)
			return daedra;
	}
	return NULL;
}

#define GUILD_ART           "classic:GILD00I0.IMG"
#define GUILD_MEMBER_ART    "classic:GILD01I0.IMG"
#define COVEN_ART           "classic:DAED00I0.IMG"

/*
 * The yellow of the words painted into GILD00I0 / GILD01I0 ("JOIN
 * GUILD", "TALK"): the service label written over the blank third row
 * takes it, in capitals and the art font (LF_UI_SKIN_ART_FONT, also
 * in the modern skin), so the three rows read as one font (M7
 * polish; the M6 verifier saw a brighter mixed-case "Make Spells").
 */
#define ART_LABEL_R (212.0f / 255.0f)
#define ART_LABEL_G (203.0f / 255.0f)
#define ART_LABEL_B (0.0f)
#define GUILD_MAIN_X        (95.0f)
#define GUILD_MAIN_Y        (75.0f)
#define GUILD_MAIN_W        (130.0f)
#define GUILD_MAIN_H        (51.0f)
#define MESSAGE_LINES       (10)
#define MESSAGE_W           (240.0f)
#define LIST_ROWS           (10)
#define PROMPT_DIGITS_MAX   (8)
#define PROMPT_TEXT_MAX     (32)

/* the parts a click acts on */
enum {
	ACT_JOIN,
	ACT_TALK,
	ACT_SERVICE,
	ACT_SERVICE2,
	ACT_EXIT,
	ACT_MESSAGE_YES,
	ACT_MESSAGE_NO,
	ACT_MESSAGE_DISMISS,
	ACT_LIST_UP,
	ACT_LIST_DOWN,
	ACT_LIST_CANCEL,
	ACT_PROMPT_FOCUS,
	ACT_PROMPT_OK,
	ACT_PROMPT_CANCEL,
	ACT_LIST_ROW = 100
};

/* what a Yes of the message box does */
typedef enum {
	PENDING_NONE,
	PENDING_JOIN,
	PENDING_TRAIN,
	PENDING_CURE,
	PENDING_SUMMON,
	PENDING_RESTORE,
	PENDING_SPYMASTER,
	PENDING_CLOSE
} Pending;

/* what the list picks */
typedef enum {
	LIST_NONE,
	LIST_TRAINING,
	LIST_ARMOR
} ListMode;

/* what the prompt asks */
typedef enum {
	PROMPT_NONE,
	PROMPT_DONATE,
	PROMPT_TELEPORT
} PromptMode;

/* the window's view state (w->guild_state) */
typedef struct {
	LfNpc          *npc;              /* ref while open */
	gint            npc_faction;
	gint            hall_faction;     /* the guild the services belong to */
	gint            building_key;
	gint            quality;
	GArray         *services;         /* LfGuildService */
	gboolean        coven;

	/* the message box */
	gchar         **lines;
	gboolean        question;
	Pending         pending;

	/* the list */
	ListMode        list;
	GArray         *skills;           /* LfSkill rows */
	GPtrArray      *armor;            /* LfItem rows */
	guint           scroll;

	/* the prompt */
	PromptMode      prompt;
	GString        *typed;

	/* the crafting station granted this tick */
	LfUiWindowKind  granted_kind;
	guint64         granted_tick;
	gboolean        granted;
} GuildState;

static void
clear_lists(GuildState *state)
{
	state->list = LIST_NONE;
	state->scroll = 0;
	g_clear_pointer(&state->skills, g_array_unref);
	g_clear_pointer(&state->armor, g_ptr_array_unref);
}

static void
guild_state_free(gpointer data)
{
	GuildState *state;

	state = (GuildState *)data;
	g_clear_object(&state->npc);
	g_clear_pointer(&state->services, g_array_unref);
	g_strfreev(state->lines);
	clear_lists(state);
	g_string_free(state->typed, TRUE);
	g_free(state);
}

static GuildState *
guild_state(LfUiWindows *w)
{
	return (GuildState *)w->guild_state;
}

gboolean
lf_ui_guild_window_grants_station(
	LfUiWindows    *w,
	LfUiWindowKind  kind
){
	g_autoptr(LfSession) session = NULL;
	GuildState *state;

	state = w != NULL ? guild_state(w) : NULL;
	if (state == NULL || !state->granted || state->granted_kind != kind)
		return FALSE;
	session = lf_ui_windows_get_session(w);
	return session != NULL && lf_session_get_tick_count(session) == state->granted_tick;
}

/* --- refresh --- */

/* the service button's label (Services.GetServiceLabelText) */
static const gchar *
service_label(LfGuildService service)
{
	switch (service) {
	case LF_GUILD_SERVICE_TRAINING:          return "Training";
	case LF_GUILD_SERVICE_QUESTS:            return "Get Quest";
	case LF_GUILD_SERVICE_REPAIR:            return "Repairs";
	case LF_GUILD_SERVICE_IDENTIFY:          return "Identify";
	case LF_GUILD_SERVICE_DONATE:            return "Make Donation";
	case LF_GUILD_SERVICE_CURE_DISEASE:      return "Cure Disease";
	case LF_GUILD_SERVICE_BUY_POTIONS:       return "Buy Potions";
	case LF_GUILD_SERVICE_MAKE_POTIONS:      return "Make Potions";
	case LF_GUILD_SERVICE_BUY_SPELLS:
	case LF_GUILD_SERVICE_BUY_SPELLS_MAGES:  return "Buy Spells";
	case LF_GUILD_SERVICE_MAKE_SPELLS:       return "Make Spells";
	case LF_GUILD_SERVICE_BUY_MAGIC_ITEMS:   return "Buy Magic Items";
	case LF_GUILD_SERVICE_MAKE_MAGIC_ITEMS:  return "Make Magic Items";
	case LF_GUILD_SERVICE_SELL_MAGIC_ITEMS:  return "Sell Magic Items";
	case LF_GUILD_SERVICE_TELEPORT:          return "Teleportation";
	case LF_GUILD_SERVICE_DAEDRA_SUMMONING:  return "Daedra Summoning";
	case LF_GUILD_SERVICE_SPYMASTER:         return "Spymaster";
	case LF_GUILD_SERVICE_BUY_SOULGEMS:      return "Buy Soul Gems";
	case LF_GUILD_SERVICE_RECEIVE_ARMOR:     return "Receive Armor";
	case LF_GUILD_SERVICE_RECEIVE_HOUSE:     return "Receive House";
	default:                                 return "?";
	}
}

/* the session's guild manager, NULL without */
static LfGuildManager *
session_guilds(LfSession *session)
{
	return session != NULL ? lf_session_get_guilds(session) : NULL;
}

/*
 * shows_join:
 * DaggerfallGuildServicePopupWindow.Setup: the join button for visitors
 * of a guild one can ask to join (the thieves and the brotherhood are
 * found by their members only, covens have none).
 */
static gboolean
shows_join(
	LfUiWindows *w,
	GuildState  *state
){
	g_autoptr(LfSession) session = NULL;
	LfGuildManager *guilds;
	LfGuild *guild;
	LfGuildKind kind;

	session = lf_ui_windows_get_session(w);
	guilds = session_guilds(session);
	guild = guilds != NULL ? lf_guild_manager_get_guild(guilds, state->hall_faction) : NULL;
	if (guild == NULL || state->coven)
		return FALSE;
	kind = lf_guild_get_kind(guild);
	if (kind == LF_GUILD_KIND_THIEVES_GUILD || kind == LF_GUILD_KIND_DARK_BROTHERHOOD)
		return FALSE;
	return !lf_guild_is_member(guild);
}

static void
refresh(LfUiWindows *w)
{
	g_autofree gchar *typed = NULL;
	GuildState *state;
	gboolean join;
	guint i;

	state = guild_state(w);
	if (state == NULL)
		return;

	/* the popup: the art, the join button, the service label */
	join = shows_join(w, state);
	lf_ui_win_set_source(w, "GuildServicesWindowMain",
	                     state->coven ? COVEN_ART : join ? GUILD_ART : GUILD_MEMBER_ART);
	lf_ui_win_set_shown(w, "GuildServicesWindowJoin", join);
	lf_ui_win_set_shown(w, "GuildServicesWindowServiceTwo", state->coven);
	{
		g_autofree gchar *label = NULL;

		/* in the art's capitals (see ART_LABEL_R) */
		if (!state->coven && state->services != NULL && state->services->len > 0)
			label = g_ascii_strup(service_label(g_array_index(state->services,
			                                                  LfGuildService, 0)), -1);
		lf_ui_win_set_text(w, "GuildServicesWindowServiceLabel", label);
	}

	/* the message box */
	lf_ui_win_set_shown(w, "GuildServicesWindowMessage", state->lines != NULL);
	for (i = 0; i < MESSAGE_LINES; i++) {
		g_autofree gchar *name = NULL;
		const gchar *line;

		name = g_strdup_printf("GuildServicesWindowMessageLine%u", i);
		line = state->lines != NULL && i < g_strv_length(state->lines) ? state->lines[i] : NULL;
		if (line != NULL && g_str_has_prefix(line, "<ce>"))
			line += strlen("<ce>");
		lf_ui_win_set_text(w, name, line);
	}
	lf_ui_win_set_shown(w, "GuildServicesWindowMessageYes", state->lines != NULL && state->question);
	lf_ui_win_set_shown(w, "GuildServicesWindowMessageNo", state->lines != NULL && state->question);
	lf_ui_win_set_shown(w, "GuildServicesWindowMessageDismiss",
	                    state->lines != NULL && !state->question);

	/* the list */
	lf_ui_win_set_shown(w, "GuildServicesWindowList", state->list != LIST_NONE);
	lf_ui_win_set_text(w, "GuildServicesWindowListTitle",
	                   state->list == LIST_TRAINING ? "Train which skill?"
	                   : state->list == LIST_ARMOR ? "Choose a piece of armor" : NULL);
	for (i = 0; i < LIST_ROWS; i++) {
		g_autofree gchar *name = NULL;
		const gchar *text;
		guint row;

		name = g_strdup_printf("GuildServicesWindowListRow%u", i);
		row = state->scroll + i;
		text = NULL;
		if (state->list == LIST_TRAINING && state->skills != NULL && row < state->skills->len)
			text = lf_enum_to_nick(LF_TYPE_SKILL, (gint)g_array_index(state->skills, LfSkill, row));
		else if (state->list == LIST_ARMOR && state->armor != NULL && row < state->armor->len)
			text = lf_item_get_name(LF_ITEM(g_ptr_array_index(state->armor, row)));
		lf_ui_win_set_shown(w, name, text != NULL);
		if (text != NULL) {
			LfUiFrame *button;

			button = lf_ui_win_get(w, name, LF_TYPE_UI_BUTTON);
			if (button != NULL)
				lf_ui_button_set_text(LF_UI_BUTTON(button), text);
		}
	}

	/* the prompt */
	lf_ui_win_set_shown(w, "GuildServicesWindowPrompt", state->prompt != PROMPT_NONE);
	lf_ui_win_set_text(w, "GuildServicesWindowPromptLabel",
	                   state->prompt == PROMPT_DONATE ? "How much will you donate?"
	                   : state->prompt == PROMPT_TELEPORT ? "Teleport to which town?" : NULL);
	typed = g_strdup_printf("%s_", state->typed->str);
	lf_ui_win_set_text(w, "GuildServicesWindowPromptText", typed);
}

/* --- the message box --- */

/* shows @lines (taken) with Yes / No when @pending is set */
static void
show_lines(
	GuildState  *state,
	gchar      **lines,
	Pending      pending
){
	g_strfreev(state->lines);
	state->lines = lines;
	state->pending = pending;
	state->question = pending != PENDING_NONE && pending != PENDING_CLOSE &&
	                  pending != PENDING_SPYMASTER;
}

/* the window's macros: the price, the title, the deity, the prince */
static LfMacroTable *
window_context(
	LfUiWindows *w,
	GuildState  *state,
	gint         amount,
	const gchar *daedra
){
	g_autoptr(LfSession) session = NULL;
	LfMacroTable *table;
	LfGuildManager *guilds;
	LfFactionTable *factions;
	LfGuild *guild;

	table = lf_macro_table_new(NULL);
	session = lf_ui_windows_get_session(w);
	guilds = session_guilds(session);
	factions = session != NULL ? lf_session_get_factions(session) : NULL;
	guild = guilds != NULL ? lf_guild_manager_get_guild(guilds, state->hall_faction) : NULL;
	if (amount >= 0) {
		g_autofree gchar *text = NULL;

		text = g_strdup_printf("%d", amount);
		lf_macro_table_set(table, "%a", text);
	}
	if (guild != NULL && lf_guild_get_rank_title(guild, -1) != NULL) {
		lf_macro_table_set(table, "%lev", lf_guild_get_rank_title(guild, -1));
		lf_macro_table_set(table, "%pct", lf_guild_get_rank_title(guild, -1));
	}
	if (guild != NULL && factions != NULL &&
	    lf_faction_table_get_name(factions, lf_guild_get_faction_id(guild)) != NULL) {
		const gchar *name;

		name = lf_faction_table_get_name(factions, lf_guild_get_faction_id(guild));
		lf_macro_table_set(table, "%fon", name);
		if (lf_guild_get_kind(guild) == LF_GUILD_KIND_TEMPLE)
			lf_macro_table_set(table, "%god", name);
	}
	if (daedra != NULL)
		lf_macro_table_set(table, "%dae", daedra);
	if (state->building_key != LF_BUILDING_KEY_NONE && session != NULL &&
	    lf_session_get_buildings(session) != NULL &&
	    lf_building_directory_get_display_name(lf_session_get_buildings(session),
	                                           state->building_key) != NULL)
		lf_macro_table_set(table, "%cpn",
			lf_building_directory_get_display_name(lf_session_get_buildings(session),
			                                       state->building_key));
	return table;
}

/* TEXT.RSC record @id (or @fallback) through the window's macros */
static void
show_text(
	LfUiWindows *w,
	guint        id,
	gboolean     random_variant,
	const gchar *fallback,
	gint         amount,
	const gchar *daedra,
	Pending      pending
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfMacroTable) context = NULL;
	GuildState *state;

	state = guild_state(w);
	session = lf_ui_windows_get_session(w);
	context = window_context(w, state, amount, daedra);
	show_lines(state, lf_society_text_or(session, id, random_variant, LF_MACRO_CONTEXT(context),
	                                     fallback),
	           pending);
}

/* a plain message (an error's text, capitalised) */
static void
show_message(
	LfUiWindows *w,
	const gchar *text,
	Pending      pending
){
	g_autofree gchar *wrapped = NULL;
	gchar *first;

	wrapped = lf_ui_win_wrap(w, text, MESSAGE_W - 12.0f);
	if (wrapped == NULL)
		wrapped = g_strdup(text);
	first = wrapped;
	if (first[0] != '\0')
		first[0] = g_ascii_toupper(first[0]);
	show_lines(guild_state(w), g_strsplit(wrapped, "\n", MESSAGE_LINES), pending);
}

/* a guilds.yaml TEXT.RSC id */
static guint
text_id(const gchar *key)
{
	g_autofree gchar *path = NULL;

	path = g_strdup_printf("texts/%s", key);
	return (guint)MAX(lf_society_table_int(NULL, "guilds", path, 0), 0);
}

/* --- the services --- */

/* closes this window and opens @kind (a refusal stays silent) */
static void
switch_to(
	LfUiWindows    *w,
	LfUiWindowKind  kind
){
	lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_GUILD_SERVICES);
	lf_ui_windows_open(w->ui, kind);
}

/* the talk window with the window's person */
static void
talk(LfUiWindows *w)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfNpc) npc = NULL;
	GuildState *state;

	state = guild_state(w);
	if (state->npc == NULL)
		return;
	npc = (LfNpc *)g_object_ref(state->npc);
	lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_GUILD_SERVICES);
	if (!lf_ui_talk_window_open(w->ui, npc, &error))
		g_debug("guild window: talk: %s", error->message);
}

/* the trade window of the hall in @mode */
static void
trade(
	LfUiWindows *w,
	LfTradeMode  mode
){
	g_autoptr(GError) error = NULL;
	GuildState *state;
	gint key;

	state = guild_state(w);
	key = state->building_key;
	lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_GUILD_SERVICES);
	if (!lf_ui_trade_window_open(w->ui, mode, key, &error))
		g_debug("guild window: trade: %s", error->message);
}

/* a crafting station, granted for this tick */
static void
station(
	LfUiWindows    *w,
	LfUiWindowKind  kind
){
	g_autoptr(LfSession) session = NULL;
	GuildState *state;

	state = guild_state(w);
	session = lf_ui_windows_get_session(w);
	state->granted = TRUE;
	state->granted_kind = kind;
	state->granted_tick = session != NULL ? lf_session_get_tick_count(session) : 0;
	switch_to(w, kind);
}

/* DaggerfallGuildServiceTraining.TrainingService: the offer */
static void
offer_training(
	LfUiWindows *w,
	LfSession   *session
){
	GuildState *state;
	gint price;

	state = guild_state(w);
	price = lf_guild_manager_get_training_price(session_guilds(session), session,
	                                            state->hall_faction);
	show_text(w, text_id("training-offer"), FALSE,
	          "Training costs %a gold. Will you train?", price, NULL, PENDING_TRAIN);
}

/* the cure's offer (DaggerfallGuildServiceCureDisease) */
static void
offer_cure(
	LfUiWindows *w,
	LfSession   *session
){
	GuildState *state;
	gint price;

	state = guild_state(w);
	price = lf_guild_manager_get_cure_price(session_guilds(session), session, state->hall_faction,
	                                        state->quality);
	if (price < 0) {
		show_text(w, text_id("no-disease"), FALSE, "You are not diseased.", -1, NULL,
		          PENDING_NONE);
	} else if (price == 0) {
		g_autoptr(GError) error = NULL;

		if (lf_guild_manager_cure(session_guilds(session), session, state->hall_faction,
		                          state->quality, &error))
			show_message(w, "In honour of the holiday you are cured free of charge.",
			             PENDING_NONE);
		else
			show_message(w, error->message, PENDING_NONE);
	} else {
		show_text(w, text_id("cure-offer"), TRUE, "The cure costs %a gold. Will you pay?",
		          price, NULL, PENDING_CURE);
	}
}

/* DaedraSummoningService: the offer, or "not today" */
static void
offer_summoning(
	LfUiWindows *w,
	LfSession   *session
){
	GuildState *state;
	LfFactionTable *factions;
	gint daedra;
	gint cost;

	state = guild_state(w);
	factions = lf_session_get_factions(session);
	if (!lf_guild_manager_get_summoning(session_guilds(session), session, state->npc_faction,
	                                    &daedra, &cost)) {
		show_text(w, text_id("summon-not-today"), TRUE, "No prince can be summoned today.", -1,
		          NULL, PENDING_NONE);
		return;
	}
	show_text(w, text_id("summon-are-you-sure"), FALSE,
	          "Summoning %dae costs %a gold. Do you dare?", cost,
	          lf_faction_table_get_name(factions, daedra), PENDING_SUMMON);
}

/* KnightlyOrder.ReceiveArmor: the pieces to choose from */
static void
offer_armor(
	LfUiWindows *w,
	LfSession   *session
){
	g_autoptr(GError) error = NULL;
	GuildState *state;
	GPtrArray *items;

	state = guild_state(w);
	items = lf_guild_manager_offer_armor(session_guilds(session), session, state->hall_faction,
	                                     &error);
	if (items == NULL) {
		if (g_error_matches(error, LF_ERROR, LF_ERROR_NOT_ALLOWED) &&
		    strstr(error->message, "already") != NULL)
			show_text(w, text_id("knight-no-armor"), FALSE, error->message, -1, NULL,
			          PENDING_NONE);
		else
			show_message(w, error->message, PENDING_NONE);
		return;
	}
	clear_lists(state);
	state->list = LIST_ARMOR;
	state->armor = items;
}

/*
 * do_service:
 * DoGuildService: the access check (insufficient rank, members only),
 * then the service.
 */
static void
do_service(
	LfUiWindows    *w,
	LfGuildService  service
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfGuildManager *guilds;
	GuildState *state;
	gint access_faction;

	state = guild_state(w);
	session = lf_ui_windows_get_session(w);
	guilds = session_guilds(session);
	if (guilds == NULL)
		return;

	/* M23: Get Quest also offers a singer's job, before this hall's own check.
	 * Off, or a player who has not joined, the offer returns 0 and sets
	 * no error, so every other guild's Get Quest is otherwise unchanged. */
	if (service == LF_GUILD_SERVICE_QUESTS && session != NULL) {
		LfBards *bards;

		bards = lf_bards_get_for_session(session);
		if (bards != NULL) {
			g_autoptr(GError) bard_error = NULL;

			(void)lf_bards_offer_job(bards, &bard_error);
		}
	}

	/* covens summon by their own faction */
	access_faction = state->coven ? state->npc_faction : state->hall_faction;
	if (!lf_guild_manager_check_service(guilds, session, access_faction, service, &error)) {
		if (strstr(error->message, "rank") != NULL)
			show_text(w, text_id("insufficient-rank"), TRUE, error->message, -1, NULL,
			          PENDING_NONE);
		else
			show_message(w, error->message, PENDING_NONE);
		return;
	}

	switch (service) {
	case LF_GUILD_SERVICE_QUESTS: {
		g_autoptr(LfNpc) npc = NULL;

		npc = state->npc != NULL ? (LfNpc *)g_object_ref(state->npc) : NULL;
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_GUILD_SERVICES);
		if (npc != NULL && !lf_ui_quest_offer_window_open(w->ui, npc, &error))
			lf_session_post_message(session, error->message);
		break;
	}
	case LF_GUILD_SERVICE_IDENTIFY:
		trade(w, LF_TRADE_MODE_IDENTIFY);
		break;
	case LF_GUILD_SERVICE_REPAIR:
		trade(w, LF_TRADE_MODE_REPAIR);
		break;
	case LF_GUILD_SERVICE_SELL_MAGIC_ITEMS:
		trade(w, LF_TRADE_MODE_SELL_MAGIC);
		break;
	case LF_GUILD_SERVICE_BUY_POTIONS:
	case LF_GUILD_SERVICE_BUY_MAGIC_ITEMS:
	case LF_GUILD_SERVICE_BUY_SOULGEMS:
		trade(w, LF_TRADE_MODE_BUY);
		break;
	case LF_GUILD_SERVICE_TRAINING:
		offer_training(w, session);
		break;
	case LF_GUILD_SERVICE_DONATE:
		state->prompt = PROMPT_DONATE;
		g_string_printf(state->typed, "%d",
		                lf_society_table_int(NULL, "guilds", "donation/default", 1000));
		break;
	case LF_GUILD_SERVICE_CURE_DISEASE:
		offer_cure(w, session);
		break;
	case LF_GUILD_SERVICE_BUY_SPELLS:
	case LF_GUILD_SERVICE_BUY_SPELLS_MAGES:
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_GUILD_SERVICES);
		lf_ui_spellbook_window_set_buy_mode(w->ui, TRUE);
		lf_ui_windows_open(w->ui, LF_UI_WINDOW_KIND_SPELLBOOK);
		break;
	case LF_GUILD_SERVICE_MAKE_SPELLS:
		station(w, LF_UI_WINDOW_KIND_SPELLMAKER);
		break;
	case LF_GUILD_SERVICE_MAKE_POTIONS:
		station(w, LF_UI_WINDOW_KIND_POTION_MAKER);
		break;
	case LF_GUILD_SERVICE_MAKE_MAGIC_ITEMS:
		station(w, LF_UI_WINDOW_KIND_ITEM_MAKER);
		break;
	case LF_GUILD_SERVICE_TELEPORT:
		/* M7 parity (U7.3): the travel map in teleport mode with
		 * DaggerfallTeleportPopUp; the typed name stays as the fallback
		 * when the map cannot open */
		if (lf_ui_teleport_window_begin(w->ui, state->hall_faction, NULL))
			break;
		state->prompt = PROMPT_TELEPORT;
		g_string_truncate(state->typed, 0);
		break;
	case LF_GUILD_SERVICE_DAEDRA_SUMMONING:
		offer_summoning(w, session);
		break;
	case LF_GUILD_SERVICE_SPYMASTER:
		show_text(w, text_id("spymaster"), TRUE, "The spymaster will see you.", -1, NULL,
		          PENDING_SPYMASTER);
		break;
	case LF_GUILD_SERVICE_RECEIVE_ARMOR:
		offer_armor(w, session);
		break;
	case LF_GUILD_SERVICE_RECEIVE_HOUSE:
		if (lf_guild_manager_receive_house(guilds, session, state->hall_faction, &error))
			show_text(w, text_id("knight-house"), FALSE, "The order gives you a house.", -1,
			          NULL, PENDING_NONE);
		else if (strstr(error->message, "highest rank") != NULL)
			show_text(w, text_id("knight-no-house"), FALSE, error->message, -1, NULL,
			          PENDING_NONE);
		else
			show_message(w, error->message, PENDING_NONE);
		break;
	default:
		show_message(w, "This service is not offered here.", PENDING_NONE);
		break;
	}
}

/* the join button: eligible (Yes / No) or not (the reason) */
static void
join(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfGuildManager *guilds;
	GuildState *state;
	LfGuild *guild;

	state = guild_state(w);
	session = lf_ui_windows_get_session(w);
	guilds = session_guilds(session);
	guild = guilds != NULL ? lf_guild_manager_get_guild(guilds, state->hall_faction) : NULL;
	if (guild == NULL) {
		show_message(w, "There is no guild to join here.", PENDING_NONE);
		return;
	}
	if (lf_guild_manager_can_join(guilds, session, state->hall_faction, &error)) {
		show_text(w, lf_guild_get_text_id(guild, "eligible"), FALSE,
		          "You may join us. Will you?", -1, NULL, PENDING_JOIN);
		return;
	}
	if (strstr(error->message, "reputation") != NULL)
		show_text(w, lf_guild_get_text_id(guild, "ineligible-reputation"), TRUE,
		          error->message, -1, NULL, PENDING_NONE);
	else if (strstr(error->message, "skills") != NULL)
		show_text(w, lf_guild_get_text_id(guild, "ineligible-skill"), TRUE,
		          error->message, -1, NULL, PENDING_NONE);
	else
		show_message(w, error->message, PENDING_NONE);
}

/* a Yes (or, with @yes FALSE, a No / a dismissal) of the message box */
static void
answer(
	LfUiWindows *w,
	gboolean     yes
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfGuildManager *guilds;
	GuildState *state;
	Pending pending;

	state = guild_state(w);
	session = lf_ui_windows_get_session(w);
	guilds = session_guilds(session);
	pending = state->pending;
	show_lines(state, NULL, PENDING_NONE);
	if (guilds == NULL)
		return;

	switch (pending) {
	case PENDING_JOIN:
		if (!yes)
			break;
		if (lf_guild_manager_join(guilds, session, state->hall_faction, &error)) {
			LfGuild *guild;

			guild = lf_guild_manager_get_guild(guilds, state->hall_faction);
			show_text(w, guild != NULL ? lf_guild_get_text_id(guild, "welcome") : 0,
			          FALSE, "Welcome to the guild.", -1, NULL, PENDING_NONE);
		} else {
			show_message(w, error->message, PENDING_NONE);
		}
		break;
	case PENDING_TRAIN: {
		LfEntity *player;
		gint price;

		if (!yes)
			break;
		player = LF_ENTITY(lf_session_get_player(session));
		price = lf_guild_manager_get_training_price(guilds, session, state->hall_faction);
		if (player == NULL || lf_entity_get_gold(player) < price) {
			show_text(w, text_id("not-enough-gold"), FALSE, "You do not have enough gold.", -1,
			          NULL, PENDING_NONE);
			break;
		}
		clear_lists(state);
		state->list = LIST_TRAINING;
		state->skills = lf_guild_manager_get_training_skills(guilds, state->hall_faction);
		break;
	}
	case PENDING_CURE:
		if (!yes)
			break;
		if (lf_guild_manager_cure(guilds, session, state->hall_faction, state->quality, &error))
			show_message(w, "You are cured.", PENDING_NONE);
		else if (strstr(error->message, "gold") != NULL)
			show_text(w, text_id("not-enough-gold"), FALSE, error->message, -1, NULL,
			          PENDING_NONE);
		else
			show_message(w, error->message, PENDING_NONE);
		break;
	case PENDING_SUMMON: {
		g_autofree gchar *quest = NULL;
		gint result;

		if (!yes)
			break;
		result = lf_guild_manager_summon(guilds, session, state->npc_faction, &quest, &error);
		if (result < 0) {
			show_message(w, error->message, PENDING_NONE);
		} else if (result == LF_GUILD_SUMMON_FAILED) {
			show_text(w, text_id("summon-failed"), FALSE, "The prince does not come.", -1, NULL,
			          PENDING_NONE);
		} else if (result == LF_GUILD_SUMMON_BEFORE) {
			show_text(w, text_id("summon-before"), TRUE, "The prince remembers you.", -1, NULL,
			          PENDING_NONE);
		} else if (quest != NULL && daedra_of_quest(quest) != NULL &&
		           lf_session_get_daedra_summoning(session) != NULL) {
			/* M7 (special lane request 10): the prince speaks in the Daedra
			 * summoned window (DaggerfallDaedraSummonedWindow) and the
			 * player accepts or refuses there; an accepted quest starts
			 * through LfDaedraSummoning::quest-requested */
			lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_GUILD_SERVICES);
			g_signal_emit_by_name(lf_session_get_daedra_summoning(session), "summoned",
			                      daedra_of_quest(quest), LF_DAEDRA_SUMMON_OFFERED);
		} else if (quest != NULL && lf_session_get_quest_machine(session) != NULL) {
			if (lf_quest_machine_start_quest_by_name(lf_session_get_quest_machine(session), quest,
			                                         &error) == 0)
				show_message(w, error->message, PENDING_NONE);
			else
				lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_GUILD_SERVICES);
		}
		break;
	}
	case PENDING_RESTORE:
		if (yes)
			lf_guild_manager_restore_attributes(guilds, session);
		break;
	case PENDING_SPYMASTER:
		talk(w);
		break;
	case PENDING_CLOSE:
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_GUILD_SERVICES);
		break;
	case PENDING_NONE:
	default:
		break;
	}
}

/* a list row: train the skill, take the armor */
static void
pick_row(
	LfUiWindows *w,
	guint        row
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfGuildManager *guilds;
	GuildState *state;

	state = guild_state(w);
	session = lf_ui_windows_get_session(w);
	guilds = session_guilds(session);
	if (guilds == NULL)
		return;

	if (state->list == LIST_TRAINING && state->skills != NULL && row < state->skills->len) {
		LfSkill skill;
		LfGuild *guild;
		LfEconomy *economy;
		LfEntity *player;

		skill = g_array_index(state->skills, LfSkill, row);
		clear_lists(state);
		guild = lf_guild_manager_get_guild(guilds, state->hall_faction);
		player = LF_ENTITY(lf_session_get_player(session));
		if (guild != NULL && player != NULL &&
		    lf_society_permanent_skill(player, skill) > lf_guild_get_training_max(guild, skill)) {
			show_text(w, text_id("training-too-skilled"), TRUE,
			          "You are too skilled for our trainers.", -1, NULL, PENDING_NONE);
			return;
		}
		economy = lf_session_get_economy(session);
		if (economy != NULL && lf_economy_train(economy, skill, state->hall_faction, &error))
			show_text(w, text_id("training-done"), FALSE, "You feel more skilled.", -1, NULL,
			          PENDING_NONE);
		else if (error != NULL && strstr(error->message, "recently") != NULL)
			show_text(w, text_id("training-too-soon"), TRUE, error->message, -1, NULL,
			          PENDING_NONE);
		else
			show_message(w, error != NULL ? error->message : "There is no trainer here.",
			             PENDING_NONE);
		return;
	}
	if (state->list == LIST_ARMOR && state->armor != NULL && row < state->armor->len) {
		g_autoptr(LfItem) item = NULL;

		item = (LfItem *)g_object_ref(g_ptr_array_index(state->armor, row));
		clear_lists(state);
		if (lf_guild_manager_take_armor(guilds, session, state->hall_faction, item, &error))
			show_text(w, text_id("knight-armor"), FALSE, "The armor is yours.", -1, NULL,
			          PENDING_NONE);
		else
			show_message(w, error->message, PENDING_NONE);
	}
}

/* the prompt's OK: donate or teleport */
static void
prompt_ok(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfGuildManager *guilds;
	GuildState *state;
	PromptMode mode;

	state = guild_state(w);
	session = lf_ui_windows_get_session(w);
	guilds = session_guilds(session);
	mode = state->prompt;
	state->prompt = PROMPT_NONE;
	if (guilds == NULL)
		return;
	if (mode == PROMPT_DONATE) {
		gint amount;

		amount = (gint)strtol(state->typed->str, NULL, 10);
		if (lf_guild_manager_donate(guilds, session, state->hall_faction, amount, &error))
			show_text(w, text_id("donation-thanks"), TRUE, "Thank you for your gift.", -1, NULL,
			          PENDING_NONE);
		else if (strstr(error->message, "gold") != NULL)
			show_text(w, text_id("donation-too-generous"), TRUE, error->message, -1, NULL,
			          PENDING_NONE);
		else
			show_message(w, error->message, PENDING_NONE);
	} else if (mode == PROMPT_TELEPORT) {
		if (lf_guild_manager_teleport(guilds, session, state->hall_faction, NULL,
		                              state->typed->str, &error))
			lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_GUILD_SERVICES);
		else
			show_message(w, error->message, PENDING_NONE);
	}
}

static void
guild_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	GuildState *state;

	(void)args;
	state = guild_state(w);
	if (state == NULL)
		return;

	/* the message box, the list and the prompt are modal */
	if (state->lines != NULL && id != ACT_MESSAGE_YES && id != ACT_MESSAGE_NO &&
	    id != ACT_MESSAGE_DISMISS)
		return;
	if (state->list != LIST_NONE && id < ACT_LIST_ROW && id != ACT_LIST_UP &&
	    id != ACT_LIST_DOWN && id != ACT_LIST_CANCEL)
		return;
	if (state->prompt != PROMPT_NONE && id != ACT_PROMPT_OK && id != ACT_PROMPT_CANCEL &&
	    id != ACT_PROMPT_FOCUS)
		return;

	switch (id) {
	case ACT_JOIN:
		join(w);
		break;
	case ACT_TALK:
		talk(w);
		return;
	case ACT_SERVICE:
		if (state->coven)
			do_service(w, LF_GUILD_SERVICE_DAEDRA_SUMMONING);
		else if (state->services != NULL && state->services->len > 0)
			do_service(w, g_array_index(state->services, LfGuildService, 0));
		break;
	case ACT_SERVICE2:
		do_service(w, LF_GUILD_SERVICE_QUESTS);
		break;
	case ACT_EXIT:
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_GUILD_SERVICES);
		return;
	case ACT_MESSAGE_YES:
		answer(w, TRUE);
		break;
	case ACT_MESSAGE_NO:
	case ACT_MESSAGE_DISMISS:
		answer(w, FALSE);
		break;
	case ACT_LIST_UP:
		if (state->scroll > 0)
			state->scroll--;
		break;
	case ACT_LIST_DOWN:
		state->scroll++;
		if ((state->skills != NULL && state->scroll + LIST_ROWS > state->skills->len) ||
		    (state->armor != NULL && state->scroll + LIST_ROWS > state->armor->len))
			state->scroll--;
		break;
	case ACT_LIST_CANCEL:
		clear_lists(state);
		break;
	case ACT_PROMPT_OK:
		prompt_ok(w);
		break;
	case ACT_PROMPT_CANCEL:
		state->prompt = PROMPT_NONE;
		break;
	case ACT_PROMPT_FOCUS:
		break;
	default:
		if (id >= ACT_LIST_ROW)
			pick_row(w, state->scroll + (guint)(id - ACT_LIST_ROW));
		break;
	}
	if (lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_GUILD_SERVICES))
		refresh(w);
}

/* typing into the prompt: digits for gold, any letter for a town */
static void
prompt_on_key(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	GuildState *state;
	const gchar *key;

	(void)frame;
	(void)slot;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = guild_state(w);
	key = args != NULL ? lf_hook_event_get_string(args, "key") : NULL;
	if (state == NULL || key == NULL || state->prompt == PROMPT_NONE) {
		lf_ui_windows_state_unref(w);
		return;
	}
	if (g_ascii_strcasecmp(key, "Enter") == 0 || g_ascii_strcasecmp(key, "Return") == 0) {
		prompt_ok(w);
	} else if (g_ascii_strcasecmp(key, "Escape") == 0) {
		state->prompt = PROMPT_NONE;
	} else if (g_ascii_strcasecmp(key, "Backspace") == 0) {
		if (state->typed->len > 0)
			g_string_truncate(state->typed, state->typed->len - 1);
	} else if (g_ascii_strcasecmp(key, "Space") == 0 && state->prompt == PROMPT_TELEPORT) {
		if (state->typed->len < PROMPT_TEXT_MAX)
			g_string_append_c(state->typed, ' ');
	} else if (strlen(key) == 1) {
		if (state->prompt == PROMPT_DONATE && g_ascii_isdigit(key[0]) &&
		    state->typed->len < PROMPT_DIGITS_MAX)
			g_string_append_c(state->typed, key[0]);
		else if (state->prompt == PROMPT_TELEPORT && g_ascii_isprint(key[0]) &&
		         state->typed->len < PROMPT_TEXT_MAX)
			g_string_append_c(state->typed, key[0]);
	}
	if (lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_GUILD_SERVICES))
		refresh(w);
	lf_ui_windows_state_unref(w);
}

/*
 * on_show:
 * OnPush: the rank check that is due, free healing (and the offer to
 * restore damaged attributes), a sorcerer's magicka.
 */
static void
on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	g_autoptr(LfSession) session = NULL;
	LfUiWindows *w;
	GuildState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = guild_state(w);
	session = lf_ui_windows_get_session(w);
	if (state != NULL) {
		show_lines(state, NULL, PENDING_NONE);
		clear_lists(state);
		state->prompt = PROMPT_NONE;
		state->granted = FALSE;
		if (session != NULL && session_guilds(session) != NULL && !state->coven) {
			guint visit;

			visit = lf_guild_manager_visit(session_guilds(session), session,
			                               state->hall_faction);
			if ((visit & LF_GUILD_VISIT_DAMAGED_ATTRIBUTES) != 0)
				show_text(w, text_id("reset-stats"), FALSE,
				          "Shall we restore your damaged attributes?", -1, NULL,
				          PENDING_RESTORE);
		}
		refresh(w);
	}
	lf_ui_windows_state_unref(w);
}

/* OnHide: the person goes */
static void
on_hide(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	GuildState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = guild_state(w);
	if (state != NULL) {
		show_lines(state, NULL, PENDING_NONE);
		clear_lists(state);
		state->prompt = PROMPT_NONE;
	}
	lf_ui_windows_state_unref(w);
}

/* --- layout --- */

/* an invisible (or labelled) button */
static LfUiFrame *
guild_button(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	const gchar  *text,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gfloat        height,
	gint          id,
	GError      **error
){
	LfUiFrame *button;

	button = lf_ui_win_make(w, "Button", name, parent, error);
	if (button == NULL)
		return NULL;
	lf_ui_win_place(button, x, y, width, height);
	lf_ui_win_on_click(button, w, guild_action, id);
	if (text != NULL) {
		LfUiFontString *label;

		lf_ui_button_set_text(LF_UI_BUTTON(button), text);
		label = lf_ui_button_get_font_string(LF_UI_BUTTON(button));
		if (label != NULL) {
			lf_ui_frame_clear_all_points(LF_UI_FRAME(label));
			lf_ui_frame_set_point(LF_UI_FRAME(label), LF_UI_POINT_CENTER, NULL,
			                      LF_UI_POINT_CENTER, 0.0f, 0.0f);
		}
	}
	return button;
}

/* a dark box over the popup */
static LfUiFrame *
modal_box(
	LfUiWindows  *w,
	LfUiFrame    *panel,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gfloat        height,
	GError      **error
){
	LfUiFrame *box;

	box = lf_ui_win_make(w, "Texture", name, panel, error);
	if (box == NULL)
		return NULL;
	lf_ui_win_place(box, x, y, width, height);
	lf_ui_texture_set_color(LF_UI_TEXTURE(box), 0.12f, 0.12f, 0.18f, 0.95f);
	lf_ui_frame_set_level(box, lf_ui_frame_get_level(panel) + 10);
	lf_ui_frame_set_mouse_enabled(box, TRUE);
	lf_ui_frame_hide(box);
	return box;
}

static void
build_message(
	LfUiWindows  *w,
	LfUiFrame    *panel,
	GError      **error
){
	LfUiFrame *box;
	guint i;

	box = modal_box(w, panel, "GuildServicesWindowMessage", (LF_UI_WIN_NATIVE_W - MESSAGE_W) / 2.0f,
	                30.0f, MESSAGE_W, 12.0f + (gfloat)MESSAGE_LINES * 9.0f + 16.0f, error);
	if (box == NULL)
		return;
	for (i = 0; i < MESSAGE_LINES; i++) {
		g_autofree gchar *name = NULL;
		LfUiFrame *line;

		name = g_strdup_printf("GuildServicesWindowMessageLine%u", i);
		line = lf_ui_win_make(w, "FontString", name, box, error);
		if (line == NULL)
			return;
		lf_ui_frame_set_point(line, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f,
		                      6.0f + (gfloat)i * 9.0f);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(line), LF_UI_JUSTIFY_CENTER);
	}
	guild_button(w, box, "GuildServicesWindowMessageYes", "Yes", MESSAGE_W / 2.0f - 50.0f,
	             12.0f + (gfloat)MESSAGE_LINES * 9.0f, 40.0f, 11.0f, ACT_MESSAGE_YES, error);
	guild_button(w, box, "GuildServicesWindowMessageNo", "No", MESSAGE_W / 2.0f + 10.0f,
	             12.0f + (gfloat)MESSAGE_LINES * 9.0f, 40.0f, 11.0f, ACT_MESSAGE_NO, error);
	guild_button(w, box, "GuildServicesWindowMessageDismiss", NULL, 0.0f, 0.0f, MESSAGE_W,
	             12.0f + (gfloat)MESSAGE_LINES * 9.0f + 16.0f, ACT_MESSAGE_DISMISS, error);
}

static void
build_list(
	LfUiWindows  *w,
	LfUiFrame    *panel,
	GError      **error
){
	LfUiFrame *box;
	LfUiFrame *title;
	guint i;

	box = modal_box(w, panel, "GuildServicesWindowList", 80.0f, 30.0f, 160.0f,
	                16.0f + (gfloat)LIST_ROWS * 11.0f + 16.0f, error);
	if (box == NULL)
		return;
	title = lf_ui_win_make(w, "FontString", "GuildServicesWindowListTitle", box, error);
	if (title != NULL)
		lf_ui_frame_set_point(title, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, 4.0f);
	for (i = 0; i < LIST_ROWS; i++) {
		g_autofree gchar *name = NULL;

		name = g_strdup_printf("GuildServicesWindowListRow%u", i);
		guild_button(w, box, name, "", 6.0f, 15.0f + (gfloat)i * 11.0f, 130.0f, 10.0f,
		             ACT_LIST_ROW + (gint)i, error);
	}
	guild_button(w, box, "GuildServicesWindowListUp", "^", 142.0f, 15.0f, 12.0f, 10.0f,
	             ACT_LIST_UP, error);
	guild_button(w, box, "GuildServicesWindowListDown", "v", 142.0f,
	             15.0f + (gfloat)(LIST_ROWS - 1) * 11.0f, 12.0f, 10.0f, ACT_LIST_DOWN, error);
	guild_button(w, box, "GuildServicesWindowListCancel", "Cancel", 60.0f,
	             18.0f + (gfloat)LIST_ROWS * 11.0f, 40.0f, 10.0f, ACT_LIST_CANCEL, error);
}

static void
build_prompt(
	LfUiWindows  *w,
	LfUiFrame    *panel,
	GError      **error
){
	LfUiFrame *box;
	LfUiFrame *child;
	LfUiFrame *field;

	box = modal_box(w, panel, "GuildServicesWindowPrompt", 70.0f, 70.0f, 180.0f, 44.0f, error);
	if (box == NULL)
		return;
	child = lf_ui_win_make(w, "FontString", "GuildServicesWindowPromptLabel", box, error);
	if (child != NULL)
		lf_ui_frame_set_point(child, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 6.0f, 4.0f);
	field = lf_ui_win_make(w, "Frame", "GuildServicesWindowPromptField", box, error);
	if (field == NULL)
		return;
	lf_ui_win_place(field, 10.0f, 15.0f, 160.0f, 10.0f);
	lf_ui_frame_set_keyboard_enabled(field, TRUE);
	lf_ui_win_on_click(field, w, guild_action, ACT_PROMPT_FOCUS);
	lf_ui_frame_set_script(field, LF_UI_SCRIPT_ON_KEY_DOWN, prompt_on_key,
	                       lf_ui_windows_state_ref(w), lf_ui_windows_state_unref);
	child = lf_ui_win_make(w, "Texture", "GuildServicesWindowPromptFieldBackground", field, error);
	if (child != NULL) {
		lf_ui_frame_set_all_points(child, NULL);
		lf_ui_texture_set_color(LF_UI_TEXTURE(child), 0.35f, 0.35f, 0.35f, 1.0f);
	}
	child = lf_ui_win_make(w, "FontString", "GuildServicesWindowPromptText", field, error);
	if (child != NULL)
		lf_ui_frame_set_point(child, LF_UI_POINT_LEFT, NULL, LF_UI_POINT_LEFT, 2.0f, 0.0f);
	guild_button(w, box, "GuildServicesWindowPromptOk", "OK", 40.0f, 30.0f, 40.0f, 10.0f,
	             ACT_PROMPT_OK, error);
	guild_button(w, box, "GuildServicesWindowPromptCancel", "Cancel", 100.0f, 30.0f, 40.0f,
	             10.0f, ACT_PROMPT_CANCEL, error);
}

/*
 * lf_ui_guild_window_create:
 * GuildServicesWindow > GuildServicesWindowPanel (320x200) >
 * GuildServicesWindowMain (the art, 130x51, centred) with the classic
 * buttons GuildServicesWindowJoin (5, 5), ...Talk (5, 14), ...Service
 * (5, 23, its label ...ServiceLabel), ...Exit (44, 33); a coven's art
 * puts talk, summon and quest there instead (...Talk is moved, ...Service
 * summons, ...ServiceTwo asks for work); then the message box, the
 * list and the prompt.
 */
LfUiFrame *
lf_ui_guild_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *main_panel;
	LfUiFrame *service;
	LfUiFrame *label;
	GuildState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_GUILD_SERVICES_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already",
		            LF_UI_GUILD_SERVICES_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);

	/* DFU clears the background: the world stays visible */
	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_GUILD_SERVICES_NAME, 0.0f, &panel, &local);

	main_panel = lf_ui_win_make(w, "Texture", "GuildServicesWindowMain", panel, &local);
	if (main_panel != NULL) {
		lf_ui_win_place(main_panel, GUILD_MAIN_X, GUILD_MAIN_Y, GUILD_MAIN_W, GUILD_MAIN_H);
		lf_ui_texture_set_source(LF_UI_TEXTURE(main_panel), GUILD_ART);
	}
	guild_button(w, main_panel, "GuildServicesWindowJoin", NULL, 5.0f, 5.0f, 120.0f, 7.0f,
	             ACT_JOIN, &local);
	guild_button(w, main_panel, "GuildServicesWindowTalk", NULL, 5.0f, 14.0f, 120.0f, 7.0f,
	             ACT_TALK, &local);
	service = guild_button(w, main_panel, "GuildServicesWindowService", NULL, 5.0f, 23.0f,
	                       120.0f, 7.0f, ACT_SERVICE, &local);
	label = lf_ui_win_make(w, "FontString", "GuildServicesWindowServiceLabel", service, &local);
	if (label != NULL) {
		lf_ui_frame_set_point(label, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0.0f, 1.0f);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(label), LF_UI_JUSTIFY_CENTER);
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(label), ART_LABEL_R, ART_LABEL_G,
		                            ART_LABEL_B, 1.0f);
		/* the art's pixel font in every skin */
		lf_ui_font_string_set_font(LF_UI_FONT_STRING(label), LF_UI_SKIN_ART_FONT);
	}
	guild_button(w, main_panel, "GuildServicesWindowServiceTwo", NULL, 5.0f, 23.0f, 120.0f, 7.0f,
	             ACT_SERVICE2, &local);
	guild_button(w, main_panel, "GuildServicesWindowExit", NULL, 44.0f, 33.0f, 43.0f, 15.0f,
	             ACT_EXIT, &local);
	if (panel != NULL) {
		build_message(w, panel, &local);
		build_list(w, panel, &local);
		build_prompt(w, panel, &local);
	}

	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_GUILD_SERVICES_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}

	state = g_new0(GuildState, 1);
	state->typed = g_string_new(NULL);
	state->building_key = LF_BUILDING_KEY_NONE;
	lf_ui_win_set_state(&w->guild_state, &w->guild_state_free, state, guild_state_free);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_HIDE, on_hide, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	refresh(w);
	return root;
}

/* the coven layout moves the talk button to the top row */
static void
place_for_coven(
	LfUiWindows *w,
	gboolean     coven
){
	LfUiFrame *button;

	button = lf_ui_win_get(w, "GuildServicesWindowTalk", LF_TYPE_UI_BUTTON);
	if (button != NULL)
		lf_ui_win_place(button, 5.0f, coven ? 5.0f : 14.0f, 120.0f, 7.0f);
	button = lf_ui_win_get(w, "GuildServicesWindowService", LF_TYPE_UI_BUTTON);
	if (button != NULL)
		lf_ui_win_place(button, 5.0f, coven ? 14.0f : 23.0f, 120.0f, 7.0f);
}

/*
 * lf_ui_guild_window_open:
 * PlayerActivate's guild service popup: the person's service
 * (lf_guild_manager_get_npc_services()), the hall the building belongs
 * to (lf_guild_manager_get_hall_faction()), the building's quality.  A
 * person without a guild service talks instead.
 */
gboolean
lf_ui_guild_window_open(
	LfUiManager  *ui,
	LfNpc        *npc,
	GError      **error
){
	g_autoptr(LfSession) session = NULL;
	LfGuildManager *guilds;
	LfBuildingDirectory *buildings;
	const LfBuildingInfo *building;
	const LfFactionData *data;
	LfUiWindows *w;
	GuildState *state;
	gint building_faction;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_NPC(npc), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = w != NULL ? guild_state(w) : NULL;
	session = w != NULL ? lf_ui_windows_get_session(w) : NULL;
	guilds = session_guilds(session);
	if (state == NULL || guilds == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "lf_ui_guild_window_open: the window is not installed");
		return FALSE;
	}

	/* the person and the hall */
	g_clear_pointer(&state->services, g_array_unref);
	state->services = lf_guild_manager_get_npc_services(guilds, lf_npc_get_faction_id(npc));
	if (state->services->len == 0)
		return lf_ui_talk_window_open(ui, npc, error);
	g_set_object(&state->npc, npc);
	state->npc_faction = lf_npc_get_faction_id(npc);
	state->building_key = lf_npc_get_building_key(npc);
	buildings = lf_session_get_buildings(session);
	building = buildings != NULL && state->building_key != LF_BUILDING_KEY_NONE
	           ? lf_building_directory_lookup(buildings, state->building_key) : NULL;
	building_faction = building != NULL ? building->faction_id : 0;
	state->quality = building != NULL ? CLAMP(building->quality, 1, 20) : 10;
	state->hall_faction = lf_guild_manager_get_hall_faction(guilds, state->npc_faction,
	                                                        building_faction);
	data = lf_faction_table_get_faction(lf_session_get_factions(session), state->npc_faction);
	state->coven = data != NULL && (data->type == (gint)LF_FACTION_TYPE_WITCHES_COVEN ||
	                                data->ggroup == (gint)LF_GUILD_GROUP_WITCHES);
	place_for_coven(w, state->coven);

	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_GUILD_SERVICES))
		lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_GUILD_SERVICES);
	if (!lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_GUILD_SERVICES)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "lf_ui_guild_window_open: the window is not installed");
		return FALSE;
	}
	refresh(w);
	return TRUE;
}
