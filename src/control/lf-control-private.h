/*
 * lf-control-private.h - the control layer's shared internals
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.1.  The command groups live in their own files
 * (lf-control-observe.c, lf-control-act.c, lf-control-session.c) and
 * register on the registry the core (lf-control.c) owns; commands that
 * end later (a walk, a fight, a wait) are "pending" entries the core
 * drives every tick and completes.
 */

#ifndef LF_CONTROL_PRIVATE_H
#define LF_CONTROL_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* the owner tag of the control layer's hook handlers */
#define LF_CONTROL_OWNER "control"
/* the owner of the control layer's own Lua context's handlers (lua command) */
#define LF_CONTROL_LUA_OWNER "control:lua"

/* game seconds an async command may take when it names no limit */
#define LF_CONTROL_DEFAULT_TIMEOUT (120.0)

/* what a pending command waits for */
typedef enum {
	LF_CONTROL_PENDING_AGENT,       /* an LfAgent goal (walk-to, goto-waypoint, fight, loot-all, exit) */
	LF_CONTROL_PENDING_ATTACK,      /* the player actor engaging one foe until it dies */
	LF_CONTROL_PENDING_MOVE,        /* a latched movement for some seconds */
	LF_CONTROL_PENDING_WAIT,        /* game seconds passing */
	LF_CONTROL_PENDING_REST,        /* LfRest until it ends */
	LF_CONTROL_PENDING_SCREENSHOT,  /* the window's next frame captured */
	LF_CONTROL_PENDING_CHECK        /* a check function decides (online answers) */
} LfControlPendingKind;

typedef struct _LfControlPending LfControlPending;

/*
 * a LF_CONTROL_PENDING_CHECK entry's test, every tick: completes the
 * call and returns TRUE when it is over
 */
typedef gboolean (*LfControlCheck)(LfControl *self, LfControlPending *pending);

struct _LfControlPending {
	LfControlPendingKind  kind;
	LrgCommandCall       *call;       /* owned */
	gulong                cancelled;  /* the call's cancelled handler */
	gdouble               started;    /* session time */
	gdouble               deadline;   /* session time; 0 none */
	LfAgentGoal           goal;
	guint                 kills;      /* the agent's counters when it started */
	guint                 looted;
	LfMotorInput          input;
	guint64               target;     /* an entity's load id */
	gchar                *path;       /* the screenshot's file */
	gboolean              finished;   /* completed: dropped on the next tick */
	LfControlCheck        check;      /* LF_CONTROL_PENDING_CHECK */
	gpointer              data;       /* owned by @data_free */
	GDestroyNotify        data_free;
	guint64               request;    /* an online request id */
	JsonNode             *reply;      /* owned: what an online answer said */
	gulong                handler;    /* a signal handler on @source */
	GObject              *source;     /* weak: the object of @handler */
};

/* a logged message line */
typedef struct {
	guint64  seq;
	gdouble  time;
	gchar   *text;
} LfControlMessage;

struct _LfControl {
	GObject             parent_instance;

	LfConfig           *config;     /* owned */
	LfHookBus          *hooks;      /* owned */
	LrgCommandRegistry *registry;   /* owned */
	LrgControlServer   *server;     /* owned, nullable */
	gchar              *instance;
	LfSession          *session;    /* owned, nullable */
	LfGame             *game;       /* weak */
	LfGame             *headless_game; /* owned: the windowless game of --headless */
	LfModHost          *mods;       /* owned, nullable */
	gboolean            headless;

	gulong              message_handler;   /* on the session */
	gboolean            hooks_connected;
	guint               draw_handler;      /* windowed polling */
	gboolean            ticked;            /* a tick ran since the last drawn frame */

	GQueue             *messages;          /* LfControlMessage */
	guint64             message_seq;

	GPtrArray          *pending;           /* LfControlPending */
	LfPlayerActor      *actor;             /* owned, nullable: attacks */
	gboolean            driving;           /* the tick driver runs */

	gpointer            lua;               /* LrgScripting, owned, nullable */
	gpointer            lua_api;           /* LfScriptApi, owned, nullable */
	gboolean            polling;
};

/* the command groups (each file registers its own) */
G_GNUC_INTERNAL void lf_control_register_observe(LfControl *self);
G_GNUC_INTERNAL void lf_control_register_act(LfControl *self);
G_GNUC_INTERNAL void lf_control_register_session(LfControl *self);
G_GNUC_INTERNAL void lf_control_register_online(LfControl *self);
/* M22 (U22.3): the multibox commands, lf-control-boxes.c */
G_GNUC_INTERNAL void lf_control_register_boxes(LfControl *self);

/* the session, or the call fails with "no game is running" */
G_GNUC_INTERNAL LfSession *lf_control_require_session(LfControl *self, LrgCommandCall *call);

/* fails @call with @error (an LF_ERROR becomes the matching command error); takes @error */
G_GNUC_INTERNAL void lf_control_fail(LrgCommandCall *call, GError *error);

/* a pending entry the tick driver completes; takes @pending */
G_GNUC_INTERNAL void lf_control_add_pending(LfControl *self, LfControlPending *pending);

/* a new pending entry for @call (referenced) */
G_GNUC_INTERNAL LfControlPending *lf_control_pending_new(LfControl *self, LfControlPendingKind kind,
                                                        LrgCommandCall *call, gdouble timeout);

/* completes every pending entry of @kind with "replaced" */
G_GNUC_INTERNAL void lf_control_replace_pending(LfControl *self, LfControlPendingKind kind);

/* the player actor attacks run through (made once) */
G_GNUC_INTERNAL LfPlayerActor *lf_control_get_actor(LfControl *self);

/* the mod host (made when none was given) */
G_GNUC_INTERNAL LfModHost *lf_control_ensure_mod_host(LfControl *self);

/* runs Lua in the control layer's own context; returns the value as JSON */
G_GNUC_INTERNAL JsonNode *lf_control_eval_lua(LfControl *self, const gchar *code, GError **error);

/* the player's feet as {x, y, z} */
G_GNUC_INTERNAL JsonObject *lf_control_point_json(const gfloat *point);

/* the messages logged after @cursor (at most @limit) */
G_GNUC_INTERNAL JsonNode *lf_control_messages_json(LfControl *self, guint64 cursor, guint limit);

/* a load id from text: decimal, '#N', or negative (JSON's signed form); *end as strtoull's */
G_GNUC_INTERNAL guint64 lf_control_parse_id(const gchar *text, gchar **end);

/* finds an entity by "nearest", "target", a load id or a name */
G_GNUC_INTERNAL LfEntity *lf_control_find_entity(LfSession *session, const gchar *what, gboolean hostile_only,
                                                 GError **error);

/* a unit of the targeting as JSON (id, kind, name, distance ...) */
G_GNUC_INTERNAL JsonObject *lf_control_unit_json(const LfTargetUnit *unit, const gfloat *from);

/* an entity as JSON (id, kind, name, health, position, distance) */
G_GNUC_INTERNAL JsonObject *lf_control_entity_json(LfEntity *entity, const gfloat *from);

/* an item as JSON (uid, name, value, weight, condition, equipped) */
G_GNUC_INTERNAL JsonObject *lf_control_item_json(LfItem *item, LfEquipTable *equipment);

/* the tab target, the focus and auto-attack as JSON */
G_GNUC_INTERNAL JsonObject *lf_control_target_json(LfSession *session);

/* whether @entity is a foe: a hostile enemy, or a realm foe's puppet */
G_GNUC_INTERNAL gboolean lf_control_is_foe(LfSession *session, LfEntity *entity);

/* runs one slash command line as a player types it; the message lines
 * it wrote come back in the result ({"messages": [...]}); NULL with @error */
G_GNUC_INTERNAL JsonObject *lf_control_run_slash(LfControl *self, const gchar *line, GError **error);

/* a JSON object node holding @object (taken) */
G_GNUC_INTERNAL JsonNode *lf_control_object_node(JsonObject *object);

/* the control layer's GObject signal: a window command for a handler */
G_GNUC_INTERNAL gboolean lf_control_emit_window_request(LfControl *self, const gchar *action,
                                                        LrgCommandCall *call);

/* the event topic the control layer publishes @point under (combat,
 * death, level-up, quest, location, chat), NULL for a hook point it does
 * not publish; the MCP server (lf-mcp-server.c) asks it so that a hook
 * the registry's event stream already carries is not recorded twice */
G_GNUC_INTERNAL const gchar *lf_control_hook_point_topic(LfHookPoint point);

G_END_DECLS

#endif /* LF_CONTROL_PRIVATE_H */
