/*
 * lf-server-world-private.h - how the server makes and drives its
 * shared world
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.1.  Not installed, not scanned.
 */

#ifndef LF_SERVER_WORLD_PRIVATE_H
#define LF_SERVER_WORLD_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/*
 * lf_server_world_new:
 * The shared world of @server (borrowed: the server owns it): reads the
 * realm clock and the receipt counter from the store and loads (or
 * creates, mode 0600) the receipt key.  It follows the server's
 * "player-joined", "player-left" and "room-opened" signals.
 */
LfServerWorld *
lf_server_world_new(
	LfServer  *server,
	GError   **error
);

/* the world messages (and U16.3's loot inside a server-run room) */
gboolean
lf_server_world_handle(
	LfServerWorld *self,
	const gchar   *account,
	guint          opcode,
	GVariant      *payload
);

/* one fixed tick of @step seconds */
void
lf_server_world_tick(
	LfServerWorld *self,
	gdouble        step
);

/* writes the clock, the counters, every character and every room memory */
gboolean
lf_server_world_save(
	LfServerWorld  *self,
	GError        **error
);

/* --- U17.3: what the server's bots read and set --- */

/* a foe of a running room (strings borrowed for the call) */
typedef struct {
	guint32      id;
	guint64      entity;
	const gchar *name;
	gboolean     alive;
	guint        health;
	guint        max_health;
	guint        level;
	gdouble      pos[3];
	gdouble      yaw;
	const gchar *target;       /* the account it fights, NULL */
} LfServerFoeView;

typedef struct {
	guint64      id;
	const gchar *name;
	guint32      value;
} LfServerItemView;

/* a container, or a slain foe's body (body: the foe's id), with loot */
typedef struct {
	guint64                 entity;
	guint32                 body;
	const gchar            *name;
	gdouble                 pos[3];
	guint                   gold;
	guint                   n_items;
	const LfServerItemView *items;
} LfServerPileView;

typedef void (*LfServerFoeFunc)  (const LfServerFoeView  *foe,
                                  gpointer                user_data);
typedef void (*LfServerPileFunc) (const LfServerPileView *pile,
                                  gpointer                user_data);

/* every foe of the running room @key; FALSE when it does not run */
gboolean
lf_server_world_foreach_foe(
	LfServerWorld   *self,
	const gchar     *key,
	LfServerFoeFunc  func,
	gpointer         user_data
);

/* every pile with gold or items of the running room @key */
gboolean
lf_server_world_foreach_pile(
	LfServerWorld    *self,
	const gchar      *key,
	LfServerPileFunc  func,
	gpointer          user_data
);

typedef struct {
	guint     level;
	guint     health;
	guint     max_health;
	guint     magicka;
	guint     max_magicka;
	gboolean  dead;
	gboolean  resting;
	guint64   last_target;     /* the entity of the foe last struck */
	guint     gold;
	guint     kills;
	guint     deaths;
	guint     items;
} LfServerVitals;

/* a playing realm character's vitals; FALSE when @account is not playing */
gboolean
lf_server_world_get_vitals(
	LfServerWorld  *self,
	const gchar    *account,
	LfServerVitals *out
);

/*
 * lf_server_world_shape_guest:
 * Gives a guest's realm character (a bot's) its class, level, health,
 * spell points and attributes (8, or NULL to keep them).  Refused for
 * a stored character.
 */
gboolean
lf_server_world_shape_guest(
	LfServerWorld *self,
	const gchar   *account,
	const gchar   *class_name,
	guint          level,
	guint          max_health,
	guint          max_magicka,
	const guint8  *attributes
);

/* the world's clock (monotonic µs, moved on by lf_server_world_advance()) */
gint64
lf_server_world_now_us(LfServerWorld *self);

/* the account the foe @entity of the running room @key fights, NULL */
const gchar *
lf_server_world_get_foe_target(
	LfServerWorld *self,
	const gchar   *key,
	guint64        entity
);

/* the foe @entity of the running room @key; FALSE when unknown */
gboolean
lf_server_world_get_foe(
	LfServerWorld   *self,
	const gchar     *key,
	guint64          entity,
	LfServerFoeView *out
);

/* where players of the running room @key start; FALSE when it does not run */
gboolean
lf_server_world_get_spawn(
	LfServerWorld *self,
	const gchar   *key,
	gdouble       *out_position
);

/* --- U17.5: what bots need of the rooms' geometry and combat --- */

/*
 * lf_server_world_find_path:
 * A path over the running room @key's walk mesh from @from to @to (feet,
 * three doubles each), crossing closed and locked doors (a bot opens,
 * picks or bashes them) but never magically held ones.  *@out_has_level tells whether the room has a
 * baked walk mesh at all (without one: walk straight).  Returns the
 * points (three floats each, *@n_points of them), NULL without a mesh
 * or a way.
 */
gfloat *
lf_server_world_find_path(
	LfServerWorld *self,
	const gchar   *key,
	const gdouble *from,
	const gdouble *to,
	guint         *n_points,
	gboolean      *out_has_level
);

/* whether the straight walk from @from to @to stays on the room's walk
 * mesh through open doors (TRUE without a mesh) */
gboolean
lf_server_world_can_walk(
	LfServerWorld *self,
	const gchar   *key,
	const gdouble *from,
	const gdouble *to
);

/* whether an eye at @from sees the chest at @to in the room (TRUE
 * without a mesh) */
gboolean
lf_server_world_sees(
	LfServerWorld *self,
	const gchar   *key,
	const gdouble *from,
	const gdouble *to
);

/* the first closed door the segment @from .. @to passes through (its
 * entity, and whether it is locked) when it is within melee-reach of
 * @from; 0 for none (or while it is further) */
guint64
lf_server_world_door_on_way(
	LfServerWorld *self,
	const gchar   *key,
	const gdouble *from,
	const gdouble *to,
	gboolean      *out_locked
);

/*
 * lf_server_world_equip_guest:
 * Gives a guest's realm character (a bot's) its skills (35, NULL to keep
 * them) and a worn iron weapon of @weapon_template (-1 for none; a bow
 * comes with @arrows arrows) from the item templates.  FALSE for a
 * stored character, or when a weapon was asked for and the realm reads
 * no items.
 */
gboolean
lf_server_world_equip_guest(
	LfServerWorld *self,
	const gchar   *account,
	gint           weapon_template,
	guint          arrows,
	const guint8  *skills
);

/* the spell points the realm character's cast of @spell costs, -1 when
 * it does not play or the spell does not parse */
gint
lf_server_world_spell_cost(
	LfServerWorld *self,
	const gchar   *account,
	const gchar   *spell
);

/* the arrows the playing realm character carries (0 without a worn bow) */
guint
lf_server_world_count_arrows(
	LfServerWorld *self,
	const gchar   *account
);

/* whether @to is in the walk mesh region of @from (both snapped to the
 * floor; doors do not split regions); TRUE without a mesh */
gboolean
lf_server_world_reachable(
	LfServerWorld *self,
	const gchar   *key,
	const gdouble *from,
	const gdouble *to
);

/* what the realm's combat did since it started (U17.5; tests and the
 * real-data smoke) */
typedef struct {
	guint64 levels;          /* walk and sight meshes made */
	guint64 paths;           /* paths foes asked for */
	guint64 paths_failed;    /* ... that found no way */
	guint64 doors_opened;    /* doors foes opened on their way */
	guint64 player_shots;    /* arrows players (and bots) loosed */
	guint64 player_casts;    /* spells players (and bots) cast */
	guint64 foe_shots;       /* arrows foes loosed */
	guint64 foe_casts;       /* spells foes cast */
	guint64 missile_hits;    /* arrows and spells that struck */
	guint64 missile_misses;  /* ... that missed (moved, out of sight) */
	guint64 foe_kills;       /* foes slain */
	guint64 refusals;        /* world actions refused */
	/* the gaps unit (M15 .. M17) */
	guint64 skills_raised;   /* skill points realm characters gained */
	guint64 damage_hooked;   /* amounts a damage handler changed */
	guint64 strafes;         /* sidesteps of foes with the enhanced tactics */
	guint64 retreats;        /* foes that fell back hurt */
	guint64 landed_shots;    /* shots and casts the game's own flight had landed */
	guint64 flights;         /* steps flying foes flew straight off the walk mesh */
} LfServerCombatStats;

void
lf_server_world_get_combat_stats(
	LfServerWorld       *self,
	LfServerCombatStats *out
);

/* the walk and sight mesh of the running room @key (NULL: none yet) */
LrgNavLevel *
lf_server_world_get_room_level(
	LfServerWorld *self,
	const gchar   *key
);

/* --- M18: the realm character as the market's item authority
 * (LfServerCharacterAuthority); every function acts on a playing,
 * non-guest account only --- */

/* the most of one material a realm character holds */
#define LF_SERVER_WORLD_MAX_MATERIALS (G_GINT64_CONSTANT(1000000))

/* whether the realm character is imported: its items and gold are the
 * server's, the market claims from and releases to it */
gboolean
lf_server_world_holds_goods(
	LfServerWorld *self,
	const gchar   *account
);

/* whether the realm character's crafts were imported: its materials are
 * the server's */
gboolean
lf_server_world_holds_materials(
	LfServerWorld *self,
	const gchar   *account
);

/* the realm's stored state (a{sv}, full reference) of the item the
 * realm character holds with @state's uid and template, its realm id in
 * @out_id; NULL with LF_ERROR_NOT_FOUND (not held, or worn) or
 * LF_ERROR_INVALID_DATA (no uid or template) */
GVariant *
lf_server_world_find_item(
	LfServerWorld  *self,
	const gchar    *account,
	GVariant       *state,
	guint64        *out_id,
	GError        **error
);

/* takes the item @id out of the realm character (saved, the character
 * message sent) */
gboolean
lf_server_world_remove_item(
	LfServerWorld *self,
	const gchar   *account,
	guint64        id
);

/* puts an item into the imported realm character (a new realm id) */
gboolean
lf_server_world_add_item(
	LfServerWorld *self,
	const gchar   *account,
	GVariant      *state,
	const gchar   *name,
	guint8         tier,
	guint32        value
);

/* takes gold from the imported realm character; LF_ERROR_NOT_FOUND when
 * it cannot pay */
gboolean
lf_server_world_take_gold(
	LfServerWorld  *self,
	const gchar    *account,
	gint64          gold,
	GError        **error
);

gboolean
lf_server_world_add_gold(
	LfServerWorld *self,
	const gchar   *account,
	gint64         gold
);

/* the realm character's count of a material resource ("m-MATERIAL-TIER"),
 * -1 when the account is not playing */
gint64
lf_server_world_get_materials(
	LfServerWorld *self,
	const gchar   *account,
	const gchar   *resource
);

/* takes materials from a realm character with imported crafts;
 * LF_ERROR_NOT_FOUND when it does not hold that many */
gboolean
lf_server_world_take_materials(
	LfServerWorld  *self,
	const gchar    *account,
	const gchar    *resource,
	gint64          count,
	GError        **error
);

gboolean
lf_server_world_add_materials(
	LfServerWorld *self,
	const gchar   *account,
	const gchar   *resource,
	gint64         count
);

/* the once-only crafts import: @materials (a{sx} of resources, nullable)
 * become the realm character's, the character marked, a "crafts-import"
 * receipt signed.  LF_ERROR_NOT_ALLOWED for a guest or a second import,
 * LF_ERROR_INVALID_DATA for a bad stack (nothing changes) */
gboolean
lf_server_world_import_crafts(
	LfServerWorld  *self,
	const gchar    *account,
	GVariant       *materials,
	GError        **error
);

/* the gaps unit: lf_server_world_import_crafts() with another record
 * (@with_kind, @with_name, @with_sections: transfer floating, nullable)
 * written in the same store transaction as the character: exactly once,
 * all or none; nothing changes in memory when the write fails */
gboolean
lf_server_world_import_crafts_with(
	LfServerWorld       *self,
	const gchar         *account,
	GVariant            *materials,
	LfServerRecordKind   with_kind,
	const gchar         *with_name,
	GVariant            *with_sections,
	GError             **error
);

/* whether the account's playing realm character imported its crafts */
gboolean
lf_server_world_crafts_imported(
	LfServerWorld *self,
	const gchar   *account
);

/* the gaps unit: the region of the Iliac Bay a room lies in (the region
 * of its map pixel on the server's map, lf_server_world_set_maps()); -1
 * without a map, for a custom interior, the sea or an unknown key */
gint
lf_server_world_get_room_region(
	LfServerWorld *self,
	const gchar   *room
);

/* the gaps unit (tests): a skill of the realm character of @account and
 * the uses tallied towards its next point; -1 when it does not play */
gint
lf_server_world_get_skill(
	LfServerWorld *self,
	const gchar   *account,
	LfSkill        skill,
	guint         *out_uses
);

/* the gaps unit (tests): the foe @foe_id of the running room @key casts
 * @spell (lf_world_spell_from_text()) at the player @account as its own
 * turn would (its classic body, a missile for spells at range); FALSE
 * when there is no such foe with a body, player or spell */
gboolean
lf_server_world_foe_cast(
	LfServerWorld *self,
	const gchar   *key,
	guint32        foe_id,
	const gchar   *account,
	const gchar   *spell
);

G_END_DECLS

#endif /* LF_SERVER_WORLD_PRIVATE_H */
