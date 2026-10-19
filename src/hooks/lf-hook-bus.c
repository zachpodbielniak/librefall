/*
 * lf-hook-bus.c - ordered, typed hook dispatch
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Data layout: one GPtrArray of HookEntry per hook point, kept sorted by
 * (priority, sequence).  Entries are reference counted so an emission
 * can hold a snapshot while handlers disconnect each other; the destroy
 * notify runs when the last reference drops.
 */

#include "librefall.h"
#include "hooks/lf-hook-event-private.h"

typedef struct {
	gint            ref_count;
	guint           id;
	guint64         sequence;   /* tie-breaker: connection order */
	gint            priority;
	gboolean        removed;    /* set on disconnect; skips pending calls */
	gchar          *owner;
	LfHookFunc      func;
	gpointer        user_data;
	GDestroyNotify  destroy;
} HookEntry;

struct _LfHookBus {
	GObject     parent_instance;

	GPtrArray  *handlers[LF_HOOK_LAST];  /* HookEntry*, sorted */
	guint       next_id;
	guint64     next_sequence;
	gchar      *default_owner;           /* applied when owner is NULL */

	/* the gaps unit: told how long each handler took (NULL: no timing) */
	LfHookBudgetFunc budget_func;
	gpointer         budget_data;
	GDestroyNotify   budget_destroy;
};

G_DEFINE_FINAL_TYPE(LfHookBus, lf_hook_bus, G_TYPE_OBJECT)

/* --- reduction table --- */

/*
 * Kept as a switch rather than a table indexed by value so adding a hook
 * point without classifying it trips -Wswitch at compile time.
 */
LfHookReduction
lf_hook_point_get_reduction(LfHookPoint point)
{
	switch (point) {
	case LF_HOOK_INPUT_ACTION:
	case LF_HOOK_CHAT_COMMAND:
	/* M16 (U16.2): a peer's body drawn by a mod, a chat line hidden */
	case LF_HOOK_PEER_BODY_DRAW:
	case LF_HOOK_CHAT_RECEIVED:
	case LF_HOOK_ACTIVATE:
	case LF_HOOK_QUEST_PROMPT:
	case LF_HOOK_QUEST_REQUEST:
	case LF_HOOK_NPC_CLICKED:
	case LF_HOOK_ENEMY_SOUND:
	case LF_HOOK_QUEST_VIDEO:
	case LF_HOOK_QUEST_HERALD:
	/* M11 (U11.3): an item's use a mod takes over */
	case LF_HOOK_ITEM_USED:
	case LF_HOOK_CARAVAN_ATTACKED:
	/* M16 (U16.5): a server command no mod registered by name */
	case LF_HOOK_SERVER_COMMAND:
	/* M17 (U17.2): a bot's line a mod says instead */
	case LF_HOOK_BOT_CHAT:
	/* M19 (U19.1): a way into a finder instance a mod (a delve) takes */
	case LF_HOOK_FINDER_ENTER:
		return LF_HOOK_REDUCTION_CONSUMABLE;

	case LF_HOOK_ASSET_TEXTURE:
	case LF_HOOK_ASSET_MODEL:
	case LF_HOOK_ASSET_BLOCK:
	case LF_HOOK_ASSET_LOCATION:
	case LF_HOOK_SPAWN_FLAT:
	case LF_HOOK_DAMAGE:
	case LF_HOOK_TOPIC_ASKED:
	case LF_HOOK_WORLD_TOOLTIP:
	case LF_HOOK_FORMULA_TO_HIT:
	case LF_HOOK_FORMULA_ARMOR:
	case LF_HOOK_FORMULA_ATTACK_DAMAGE:
	case LF_HOOK_FORMULA_SKILL_GAIN:
	case LF_HOOK_FORMULA_PRICE:
	case LF_HOOK_FORMULA_LOOT_LEVEL:
	case LF_HOOK_FORMULA_GOLD:
	case LF_HOOK_FORMULA_ENCUMBRANCE:
	case LF_HOOK_FORMULA_LOCKPICK:
	case LF_HOOK_FORMULA_MOVE_SPEED:
	case LF_HOOK_FORMULA_FALL_DAMAGE:
	/* M11 (U11.1): a generated pile or body, a piece's tier */
	case LF_HOOK_LOOT_GENERATED:
	case LF_HOOK_LOOT_TIER:
	/* M11 (U11.2): a foe promoted to elite or champion */
	case LF_HOOK_ENEMY_PROMOTED:
	/* M11 (U11.3): the loot material and climbing formulas */
	case LF_HOOK_FORMULA_LOOT_MATERIAL:
	case LF_HOOK_FORMULA_CLIMB:
	/* M11 (U11.4): a spell's cost and an effect's magnitude */
	case LF_HOOK_FORMULA_SPELL_COST:
	case LF_HOOK_FORMULA_SPELL_MAGNITUDE:
	/* M11 (U11.5): a respawn's penalties, an arrow's recovery */
	case LF_HOOK_PLAYER_RESPAWN:
	case LF_HOOK_ARROW_LANDED:
	case LF_HOOK_PROFESSION_GATHERED:
	/* M13 (U13.5): a property's value, a business's customers */
	case LF_HOOK_ESTATE_PRICE:
	case LF_HOOK_BUSINESS_DEMAND:
	case LF_HOOK_LIVING_ACTIVITY:
	case LF_HOOK_RAID_DEFEND:
	/* M15 (U15.2): a prize's cargo */
	case LF_HOOK_SHIP_CAPTURED:
	/* M16 (U16.5): chat filters on the realm server */
	case LF_HOOK_SERVER_CHAT:
	/* M21 (U21.4): the loot filter's decision */
	case LF_HOOK_LOOT_FILTER_DECIDE:
	/* M21 (U21.6): release, healer choice and resurrection */
	case LF_HOOK_SPIRIT_RELEASE:
	case LF_HOOK_SPIRIT_HEALER:
	case LF_HOOK_SPIRIT_RESURRECT:
		return LF_HOOK_REDUCTION_TRANSFORM;

	case LF_HOOK_TRAVEL_REQUEST:
	case LF_HOOK_ENTER_BUILDING:
	case LF_HOOK_REST_START:
	case LF_HOOK_SPELL_CAST:
	case LF_HOOK_BUILDING_LOCKED:
	/* M21 (U21.4): a custom loot filter predicate */
	case LF_HOOK_LOOT_FILTER_PREDICATE:
	case LF_HOOK_QUEST_ABANDONED:
	case LF_HOOK_ACTION_USED:
	/* M13 (U13.8): a guild's expulsion may become probation */
	case LF_HOOK_GUILD_EXPELLING:
		return LF_HOOK_REDUCTION_DECISION;

	case LF_HOOK_CONFIG_LOADED:
	case LF_HOOK_STARTUP:
	case LF_HOOK_ARENA2_MOUNTED:
	case LF_HOOK_MODS_LOADED:
	case LF_HOOK_WORLD_READY:
	case LF_HOOK_PRE_UPDATE:
	case LF_HOOK_POST_UPDATE:
	case LF_HOOK_PRE_DRAW:
	case LF_HOOK_POST_DRAW:
	case LF_HOOK_DRAW_HUD:
	case LF_HOOK_LOCATION_ENTER:
	case LF_HOOK_LOCATION_EXIT:
	case LF_HOOK_DUNGEON_ENTER:
	case LF_HOOK_DUNGEON_EXIT:
	case LF_HOOK_INTERIOR_ENTER:
	case LF_HOOK_INTERIOR_EXIT:
	case LF_HOOK_MAP_PIXEL_CHANGED:
	case LF_HOOK_TIME_OF_DAY:
	case LF_HOOK_WEATHER_CHANGED:
	case LF_HOOK_CAMERA_MODE_CHANGED:
	case LF_HOOK_SAVE:
	case LF_HOOK_LOAD:
	case LF_HOOK_SHUTDOWN:
	case LF_HOOK_SPACE_CHANGED:
	case LF_HOOK_NEW_GAME:
	case LF_HOOK_ACTION_TRIGGERED:
	case LF_HOOK_DOOR_OPENED:
	case LF_HOOK_PLAYER_LANDED:
	case LF_HOOK_UI_EVENT:
	case LF_HOOK_UI_FRAME_CREATED:
	case LF_HOOK_ENTITY_SPAWNED:
	case LF_HOOK_ENTITY_DIED:
	case LF_HOOK_ITEM_PICKED_UP:
	case LF_HOOK_INVENTORY_CHANGED:
	case LF_HOOK_PLAYER_DIED:
	case LF_HOOK_LEVEL_UP:
	case LF_HOOK_SAVE_SLOT_WRITTEN:
	case LF_HOOK_CHARACTER_CREATED:
	case LF_HOOK_REST_END:
	case LF_HOOK_MUSIC_CHANGED:
	case LF_HOOK_VIDEO_STARTED:
	case LF_HOOK_VIDEO_FINISHED:
	case LF_HOOK_SPELL_HIT:
	case LF_HOOK_EFFECT_STARTED:
	case LF_HOOK_EFFECT_ENDED:
	case LF_HOOK_EFFECT_ROUND:
	case LF_HOOK_MAGIC_ROUND:
	case LF_HOOK_QUEST_STARTED:
	case LF_HOOK_QUEST_ENDED:
	case LF_HOOK_QUEST_TASK_SET:
	case LF_HOOK_QUEST_MESSAGE:
	case LF_HOOK_TALK_STARTED:
	case LF_HOOK_TALK_ENDED:
	case LF_HOOK_REPUTATION_CHANGED:
	case LF_HOOK_FACTION_JOINED:
	case LF_HOOK_GUILD_PROMOTED:
	case LF_HOOK_ITEM_BOUGHT:
	case LF_HOOK_ITEM_SOLD:
	case LF_HOOK_CRIME_COMMITTED:
	case LF_HOOK_ARRESTED:
	case LF_HOOK_SENTENCED:
	case LF_HOOK_CURSE_CHANGED:
	case LF_HOOK_DAEDRA_SUMMONED:
	case LF_HOOK_ENEMY_PACIFIED:
	case LF_HOOK_ENEMY_PATH:
	case LF_HOOK_GAME_COMPLETED:
	case LF_HOOK_QUEST_TRACKED:
	case LF_HOOK_MACRO_FINISHED:
	case LF_HOOK_DAMAGE_APPLIED:
	case LF_HOOK_SKILL_RAISED:
	case LF_HOOK_ACHIEVEMENT_UNLOCKED:
	case LF_HOOK_MOD_SETTING_CHANGED:
	case LF_HOOK_AUTOPLAY_CHANGED:
	case LF_HOOK_TRAVEL_STARTED:
	case LF_HOOK_TRAVEL_STOPPED:
	/* M12 (U12.3): revenants and feuds */
	case LF_HOOK_REVENANT_CREATED:
	case LF_HOOK_REVENANT_RETURNED:
	case LF_HOOK_REVENANT_ENDED:
	case LF_HOOK_WATCH_CALLED:
	/* M12 (U12.5): a delve run started, a delve run completed */
	case LF_HOOK_DELVE_STARTED:
	case LF_HOOK_DELVE_COMPLETED:
	case LF_HOOK_PROFESSION_CRAFTED:
	case LF_HOOK_FISH_CAUGHT:
	/* M13 (U13.2): world quests started, completed and expired */
	case LF_HOOK_WORLD_QUEST_STARTED:
	case LF_HOOK_WORLD_QUEST_COMPLETED:
	case LF_HOOK_WORLD_QUEST_EXPIRED:
	/* M13 (U13.3): hunts */
	case LF_HOOK_HUNT_STARTED:
	case LF_HOOK_HUNT_ENDED:
	/* M13 (U13.4): gates and world bosses */
	case LF_HOOK_GATE_OPENED:
	case LF_HOOK_GATE_CLOSED:
	case LF_HOOK_WORLD_BOSS_SPAWNED:
	case LF_HOOK_WORLD_BOSS_DEFEATED:
	/* M13 (U13.5): estate, business and investment events */
	case LF_HOOK_ESTATE_EVENT:
	case LF_HOOK_BUSINESS_EVENT:
	case LF_HOOK_INVESTMENT_EVENT:
	case LF_HOOK_LIVING_GROUP_SPAWNED:
	case LF_HOOK_RAID_ANNOUNCED:
	case LF_HOOK_RAID_ENDED:
	case LF_HOOK_SURVIVAL_THRESHOLD:
	/* M13 (U13.8): law and standing */
	case LF_HOOK_LAW_CHALLENGED:
	case LF_HOOK_LAW_ANSWERED:
	case LF_HOOK_BOUNTY_CHANGED:
	case LF_HOOK_BANISHMENT_CHANGED:
	case LF_HOOK_PENANCE_DONE:
	case LF_HOOK_GUILD_PROBATION:
	case LF_HOOK_ITEM_FENCED:
	case LF_HOOK_COMMUNITY_SERVICE:
	/* M13 (U13.9): the activities' events */
	case LF_HOOK_ACTIVITY_EVENT:
	/* M15 (U15.2): a fight joined, a ship gone down */
	case LF_HOOK_NAVAL_ENGAGED:
	case LF_HOOK_SHIP_SUNK:
	/* M16 (U16.3): a group member's kill near the player */
	case LF_HOOK_PARTY_KILL_CREDIT:
	/* M16 (U16.5): the realm server's events */
	case LF_HOOK_SERVER_PLAYER_JOINED:
	case LF_HOOK_SERVER_PLAYER_LEFT:
	case LF_HOOK_SERVER_ROOM_OPENED:
	case LF_HOOK_SERVER_ROOM_CLOSED:
	/* M19 (U19.4): the big content's events */
	case LF_HOOK_BIG_CONTENT_EVENT:
	/* M21 (U21.2): appearances collected and applied */
	case LF_HOOK_APPEARANCE_UNLOCKED:
	case LF_HOOK_TRANSMOG_APPLIED:
	/* M21 (U21.3): an item tooltip was assembled */
	case LF_HOOK_ITEM_TOOLTIP:
	/* G7: a location was discovered on the map */
	case LF_HOOK_LOCATION_DISCOVERED:
	case LF_HOOK_LAST:
	default:
		return LF_HOOK_REDUCTION_BROADCAST;
	}
}

/* --- entry lifetime --- */

static HookEntry *
hook_entry_ref(HookEntry *entry)
{
	entry->ref_count++;
	return entry;
}

static void
hook_entry_unref(gpointer data)
{
	HookEntry *entry;

	entry = (HookEntry *)data;
	if (--entry->ref_count > 0)
		return;

	/* last reference: no emission can still call the handler */
	if (entry->destroy != NULL)
		entry->destroy(entry->user_data);
	g_free(entry->owner);
	g_free(entry);
}

static gpointer
hook_entry_copy(
	gconstpointer src,
	gpointer      user_data
){
	(void)user_data;
	return hook_entry_ref((HookEntry *)src);
}

/*
 * compare_entries:
 * Relational comparison (never subtraction, which overflows for
 * extreme priorities) on priority, then connection order.
 */
static gint
compare_entries(
	const HookEntry *a,
	const HookEntry *b
){
	if (a->priority < b->priority)
		return -1;
	if (a->priority > b->priority)
		return 1;
	if (a->sequence < b->sequence)
		return -1;
	if (a->sequence > b->sequence)
		return 1;
	return 0;
}

/* --- GObject lifecycle --- */

static void
lf_hook_bus_dispose(GObject *object)
{
	LfHookBus *self;
	guint i;

	self = LF_HOOK_BUS(object);
	lf_hook_bus_set_budget_func(self, NULL, NULL, NULL);

	/* mark every entry removed so a snapshot held by an in-progress
	 * emission does not call into a dying bus's handlers */
	for (i = 0; i < LF_HOOK_LAST; i++) {
		if (self->handlers[i] != NULL) {
			guint j;

			for (j = 0; j < self->handlers[i]->len; j++)
				((HookEntry *)g_ptr_array_index(self->handlers[i], j))->removed = TRUE;
			g_clear_pointer(&self->handlers[i], g_ptr_array_unref);
		}
	}

	G_OBJECT_CLASS(lf_hook_bus_parent_class)->dispose(object);
}

static void
lf_hook_bus_finalize(GObject *object)
{
	LfHookBus *self;

	self = LF_HOOK_BUS(object);
	g_free(self->default_owner);

	G_OBJECT_CLASS(lf_hook_bus_parent_class)->finalize(object);
}

static void
lf_hook_bus_class_init(LfHookBusClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_hook_bus_dispose;
	object_class->finalize = lf_hook_bus_finalize;
}

static void
lf_hook_bus_init(LfHookBus *self)
{
	guint i;

	for (i = 0; i < LF_HOOK_LAST; i++)
		self->handlers[i] = g_ptr_array_new_with_free_func(hook_entry_unref);
	self->next_id = 1;
	self->next_sequence = 0;
	self->default_owner = NULL;
}

/* --- public API --- */

LfHookBus *
lf_hook_bus_new(void)
{
	return (LfHookBus *)g_object_new(LF_TYPE_HOOK_BUS, NULL);
}

LfHookBus *
lf_hook_bus_get_default(void)
{
	static LfHookBus *default_bus = NULL;

	/* intentionally never freed: the default bus lives as long as the
	 * process, like the GType system that C configs register into */
	if (g_once_init_enter_pointer(&default_bus))
		g_once_init_leave_pointer(&default_bus, lf_hook_bus_new());

	return default_bus;
}

guint
lf_hook_bus_connect(
	LfHookBus      *self,
	LfHookPoint     point,
	LfHookFunc      func,
	gpointer        user_data,
	GDestroyNotify  destroy,
	gint            priority
){
	return lf_hook_bus_connect_full(self, point, NULL, func, user_data,
	                                destroy, priority);
}

guint
lf_hook_bus_connect_full(
	LfHookBus      *self,
	LfHookPoint     point,
	const gchar    *owner,
	LfHookFunc      func,
	gpointer        user_data,
	GDestroyNotify  destroy,
	gint            priority
){
	HookEntry *entry;
	GPtrArray *list;
	guint pos;

	g_return_val_if_fail(LF_IS_HOOK_BUS(self), 0);
	g_return_val_if_fail(point < LF_HOOK_LAST, 0);
	g_return_val_if_fail(func != NULL, 0);

	entry = g_new0(HookEntry, 1);
	entry->ref_count = 1;
	entry->id = self->next_id++;
	entry->sequence = self->next_sequence++;
	entry->priority = priority;
	entry->removed = FALSE;
	entry->owner = g_strdup(owner != NULL ? owner : self->default_owner);
	entry->func = func;
	entry->user_data = user_data;
	entry->destroy = destroy;

	/* insert after every entry that sorts before it; lists are short
	 * (tens of handlers) so a linear scan beats a tree */
	list = self->handlers[point];
	for (pos = 0; pos < list->len; pos++) {
		if (compare_entries(entry, (HookEntry *)g_ptr_array_index(list, pos)) < 0)
			break;
	}
	g_ptr_array_insert(list, (gint)pos, entry);

	return entry->id;
}

guint
lf_hook_bus_connect_by_name(
	LfHookBus      *self,
	const gchar    *hook_name,
	const gchar    *owner,
	LfHookFunc      func,
	gpointer        user_data,
	GDestroyNotify  destroy,
	gint            priority,
	GError        **error
){
	gint point;

	g_return_val_if_fail(LF_IS_HOOK_BUS(self), 0);
	g_return_val_if_fail(func != NULL, 0);

	if (!lf_enum_from_nick(LF_TYPE_HOOK_POINT, hook_name, &point) ||
	    point == LF_HOOK_LAST) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "unknown hook '%s'", hook_name != NULL ? hook_name : "(null)");
		/* ownership of user_data was transferred; honour it */
		if (destroy != NULL)
			destroy(user_data);
		return 0;
	}

	return lf_hook_bus_connect_full(self, (LfHookPoint)point, owner, func,
	                                user_data, destroy, priority);
}

void
lf_hook_bus_set_default_owner(
	LfHookBus   *self,
	const gchar *owner
){
	g_return_if_fail(LF_IS_HOOK_BUS(self));

	g_free(self->default_owner);
	self->default_owner = g_strdup(owner);
}

/* the tag set by lf_hook_bus_set_default_owner(), borrowed */
const gchar *
lf_hook_bus_get_default_owner(LfHookBus *self)
{
	g_return_val_if_fail(LF_IS_HOOK_BUS(self), NULL);

	return self->default_owner;
}

gboolean
lf_hook_bus_disconnect(
	LfHookBus *self,
	guint      handler_id
){
	guint i;
	guint j;

	g_return_val_if_fail(LF_IS_HOOK_BUS(self), FALSE);

	if (handler_id == 0)
		return FALSE;

	for (i = 0; i < LF_HOOK_LAST; i++) {
		GPtrArray *list;

		list = self->handlers[i];
		for (j = 0; j < list->len; j++) {
			HookEntry *entry;

			entry = (HookEntry *)g_ptr_array_index(list, j);
			if (entry->id == handler_id) {
				entry->removed = TRUE;
				g_ptr_array_remove_index(list, j);
				return TRUE;
			}
		}
	}

	return FALSE;
}

guint
lf_hook_bus_disconnect_owner(
	LfHookBus   *self,
	const gchar *owner
){
	guint removed;
	guint i;

	g_return_val_if_fail(LF_IS_HOOK_BUS(self), 0);
	g_return_val_if_fail(owner != NULL, 0);

	removed = 0;
	for (i = 0; i < LF_HOOK_LAST; i++) {
		GPtrArray *list;
		guint j;

		list = self->handlers[i];
		j = 0;
		while (j < list->len) {
			HookEntry *entry;

			entry = (HookEntry *)g_ptr_array_index(list, j);
			if (g_strcmp0(entry->owner, owner) == 0) {
				entry->removed = TRUE;
				g_ptr_array_remove_index(list, j);
				removed++;
			} else {
				j++;
			}
		}
	}

	return removed;
}

guint
lf_hook_bus_get_handler_count(
	LfHookBus   *self,
	LfHookPoint  point
){
	g_return_val_if_fail(LF_IS_HOOK_BUS(self), 0);
	g_return_val_if_fail(point < LF_HOOK_LAST, 0);

	return self->handlers[point]->len;
}

gboolean
lf_hook_bus_emit(
	LfHookBus   *self,
	LfHookEvent *event
){
	g_autoptr(GPtrArray) snapshot = NULL;
	g_autoptr(LfHookBus) keep_alive = NULL;
	LfHookPoint point;
	LfHookReduction reduction;
	gboolean any_allow;
	gboolean any_deny;
	gboolean consumed;
	guint i;

	g_return_val_if_fail(LF_IS_HOOK_BUS(self), FALSE);
	g_return_val_if_fail(LF_IS_HOOK_EVENT(event), FALSE);

	point = lf_hook_event_get_point(event);
	reduction = lf_hook_point_get_reduction(point);

	/* fast path: nothing connected, so nothing consumed or denied */
	if (self->handlers[point]->len == 0) {
		lf_hook_event_set_decision(event, LF_HOOK_DECISION_NO_OPINION);
		return reduction != LF_HOOK_REDUCTION_CONSUMABLE;
	}

	/* a handler may drop the last external reference to the bus */
	keep_alive = (LfHookBus *)g_object_ref(self);
	snapshot = g_ptr_array_copy(self->handlers[point], hook_entry_copy, NULL);
	g_ptr_array_set_free_func(snapshot, hook_entry_unref);

	any_allow = FALSE;
	any_deny = FALSE;
	consumed = FALSE;

	for (i = 0; i < snapshot->len; i++) {
		HookEntry *entry;
		gboolean handled;
		LfHookDecision vote;

		entry = (HookEntry *)g_ptr_array_index(snapshot, i);
		if (entry->removed)
			continue;

		lf_hook_event_begin_handler(event);
		if (self->budget_func != NULL) {
			gint64 started;

			/* the gaps unit: the handler's time for its owner's budget */
			started = g_get_monotonic_time();
			handled = entry->func(event, entry->user_data);
			if (self->budget_func != NULL)
				self->budget_func(self, entry->owner, point, g_get_monotonic_time() - started,
				                  self->budget_data);
		} else {
			handled = entry->func(event, entry->user_data);
		}
		vote = lf_hook_event_end_handler(event);

		if (reduction == LF_HOOK_REDUCTION_DECISION) {
			if (vote == LF_HOOK_DECISION_DENY)
				any_deny = TRUE;
			else if (vote == LF_HOOK_DECISION_ALLOW)
				any_allow = TRUE;
		}

		if (reduction == LF_HOOK_REDUCTION_CONSUMABLE && handled) {
			consumed = TRUE;
			break;
		}
	}

	/* combine decision votes: deny beats allow beats no opinion */
	if (any_deny)
		lf_hook_event_set_decision(event, LF_HOOK_DECISION_DENY);
	else if (any_allow)
		lf_hook_event_set_decision(event, LF_HOOK_DECISION_ALLOW);
	else
		lf_hook_event_set_decision(event, LF_HOOK_DECISION_NO_OPINION);

	switch (reduction) {
	case LF_HOOK_REDUCTION_CONSUMABLE:
		return consumed;
	case LF_HOOK_REDUCTION_DECISION:
		return !any_deny;
	case LF_HOOK_REDUCTION_BROADCAST:
	case LF_HOOK_REDUCTION_TRANSFORM:
	default:
		return TRUE;
	}
}

gboolean
lf_hook_bus_emit_simple(
	LfHookBus   *self,
	LfHookPoint  point
){
	g_autoptr(LfHookEvent) event = NULL;

	g_return_val_if_fail(LF_IS_HOOK_BUS(self), FALSE);
	g_return_val_if_fail(point < LF_HOOK_LAST, FALSE);

	event = lf_hook_event_new(point);
	return lf_hook_bus_emit(self, event);
}

void
lf_hook_bus_set_budget_func(
	LfHookBus        *self,
	LfHookBudgetFunc  func,
	gpointer          user_data,
	GDestroyNotify    destroy
){
	GDestroyNotify old_destroy;
	gpointer old_data;

	g_return_if_fail(LF_IS_HOOK_BUS(self));

	old_destroy = self->budget_destroy;
	old_data = self->budget_data;
	self->budget_func = func;
	self->budget_data = user_data;
	self->budget_destroy = destroy;
	if (old_destroy != NULL)
		old_destroy(old_data);
}
