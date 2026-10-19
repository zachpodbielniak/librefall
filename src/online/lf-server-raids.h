/*
 * lf-server-raids.h - world raids run by the realm: world bosses, Oblivion
 *                     gates and town raids (M19, U19.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.3.  #LfServerRaids is owned by the #LfServer
 * (lf_server_get_raids()) and runs on its thread after the shared world at
 * every realm tick.  With the server key raids-enabled it runs three kinds
 * of group content in the rooms of the shared world (lf-server-world.h):
 *
 * - world bosses in the style of Mists of Pandaria's: one boss per region
 *   on a timer (the realm clock), announced to everyone, standing at its
 *   site; everybody who hurts it or stands within range tags it (not just
 *   the first), it scales to how many are there, calls adds as its health
 *   falls, resets when nobody is left, and on its death every tagged
 *   player not locked out gets personal rewards: gold, renown, loot and,
 *   rarely, the region's mount.  One reward per region per week
 *   (#LrgMmoLockout), persisted;
 * - Oblivion gates as world raids: a gate opens at a town on the realm
 *   clock; Daedra pour out in waves round its portal while its warden
 *   stands at the mouth; killing the warden closes the gate, a gate left
 *   open collapses;
 * - town raids: raiders attack a town in waves, the last led by their
 *   captain; the raid is won when the captain falls and lost when the
 *   time runs out.
 *
 * Sites come from the host (lf_server_raids_add_site(), or the server key
 * raids-sites): a boss site names a region and a room, a town site a town
 * and a room.  Exterior rooms work: the game shows the server's foes as
 * puppets there (lf-world-game.c).
 *
 * Server state: the world record's section "raids" (version 1).  See
 * docs/online/raids.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SERVER_RAIDS_H
#define LF_SERVER_RAIDS_H

#include <glib-object.h>

#include "lf-types.h"
#include "items/lf-item-template-table.h"
#include "online/lf-server-session-source.h"

G_BEGIN_DECLS

/**
 * LF_SERVER_RAIDS_SECTION:
 *
 * The section of the world record the raids are stored in (version 2):
 * the regions' boss timers, the lockouts, the mounts won, the counters,
 * the damage of raided towns and the rewards owed to players who were
 * away (version 1 had neither).
 */
#define LF_SERVER_RAIDS_SECTION "raids"

/**
 * LF_SERVER_RAIDS_GATE_EVENT:
 *
 * The realm event (lf_server_world_schedule()) on which a gate may open.
 */
#define LF_SERVER_RAIDS_GATE_EVENT "raids-gate"

/**
 * LF_SERVER_RAIDS_TOWN_EVENT:
 *
 * The realm event on which a town raid may start.
 */
#define LF_SERVER_RAIDS_TOWN_EVENT "raids-town"

/**
 * LF_SERVER_RAIDS_MAX_SIZE:
 *
 * The most players a raid scales for.
 */
#define LF_SERVER_RAIDS_MAX_SIZE (40)

/**
 * LF_SERVER_RAIDS_MAX_SITES:
 *
 * The most sites a realm holds.
 */
#define LF_SERVER_RAIDS_MAX_SITES (256)

/**
 * LfRaidKind:
 * @LF_RAID_KIND_WORLD_BOSS: a region's world boss (nick "world-boss")
 * @LF_RAID_KIND_GATE: an Oblivion gate (nick "gate")
 * @LF_RAID_KIND_TOWN: a raid on a town (nick "town")
 *
 * What kind of raid.
 */
typedef enum {
	LF_RAID_KIND_WORLD_BOSS,
	LF_RAID_KIND_GATE,
	LF_RAID_KIND_TOWN
} LfRaidKind;

GType lf_raid_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_RAID_KIND (lf_raid_kind_get_type())

/**
 * LfRaidState:
 * @LF_RAID_STATE_WAITING: a region's boss timer runs (nick "waiting")
 * @LF_RAID_STATE_ACTIVE: the raid stands and may be fought (nick "active")
 * @LF_RAID_STATE_WON: the raid was won (nick "won")
 * @LF_RAID_STATE_FAILED: the gate collapsed, the town fell (nick "failed")
 *
 * Where a raid is.  Only waiting bosses and active raids are listed.
 */
typedef enum {
	LF_RAID_STATE_WAITING,
	LF_RAID_STATE_ACTIVE,
	LF_RAID_STATE_WON,
	LF_RAID_STATE_FAILED
} LfRaidState;

GType lf_raid_state_get_type(void) G_GNUC_CONST;
#define LF_TYPE_RAID_STATE (lf_raid_state_get_type())

/**
 * LfRaidNotice:
 * @LF_RAID_NOTICE_ANNOUNCE: a raid appeared (everyone hears it) (nick
 *   "announce")
 * @LF_RAID_NOTICE_PHASE: the boss entered a new phase (nick "phase")
 * @LF_RAID_NOTICE_WAVE: a wave of raiders came (nick "wave")
 * @LF_RAID_NOTICE_WON: the raid was won (nick "won")
 * @LF_RAID_NOTICE_FAILED: the raid was lost (nick "failed")
 * @LF_RAID_NOTICE_REWARD: what the player was paid (nick "reward")
 * @LF_RAID_NOTICE_LOCKED: the player is locked out of the loot (nick
 *   "locked")
 * @LF_RAID_NOTICE_STATUS: a line of the raid the player is in (nick
 *   "status")
 * @LF_RAID_NOTICE_LIST: a line of the list of raids (nick "list")
 * @LF_RAID_NOTICE_TAGGED: the player tagged the raid's boss (nick
 *   "tagged")
 * @LF_RAID_NOTICE_WATCH: the town watch took up arms, or one of its
 *   guards fell (nick "watch")
 * @LF_RAID_NOTICE_SIGIL: a gate's warden fell: the sigil stone in its
 *   plane is unguarded (nick "sigil")
 * @LF_RAID_NOTICE_DAMAGE: a town lies wrecked, or rebuilt (nick "damage")
 * @LF_RAID_NOTICE_OWED: what the player was paid while away (nick "owed")
 *
 * The number of a world event of kind %LF_WORLD_EVENT_RAID: what the
 * line is about.
 */
typedef enum {
	LF_RAID_NOTICE_ANNOUNCE,
	LF_RAID_NOTICE_PHASE,
	LF_RAID_NOTICE_WAVE,
	LF_RAID_NOTICE_WON,
	LF_RAID_NOTICE_FAILED,
	LF_RAID_NOTICE_REWARD,
	LF_RAID_NOTICE_LOCKED,
	LF_RAID_NOTICE_STATUS,
	LF_RAID_NOTICE_LIST,
	LF_RAID_NOTICE_TAGGED,
	LF_RAID_NOTICE_WATCH,
	LF_RAID_NOTICE_SIGIL,
	LF_RAID_NOTICE_DAMAGE,
	LF_RAID_NOTICE_OWED
} LfRaidNotice;

GType lf_raid_notice_get_type(void) G_GNUC_CONST;
#define LF_TYPE_RAID_NOTICE (lf_raid_notice_get_type())

/**
 * LfRaidSiteKind:
 * @LF_RAID_SITE_BOSS: where a region's world boss stands (nick "boss")
 * @LF_RAID_SITE_TOWN: a town gates and town raids may come to (nick
 *   "town")
 *
 * What a site is for.
 */
typedef enum {
	LF_RAID_SITE_BOSS,
	LF_RAID_SITE_TOWN
} LfRaidSiteKind;

GType lf_raid_site_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_RAID_SITE_KIND (lf_raid_site_kind_get_type())

/**
 * LfRaid:
 * @id: the raid's number (0 for a boss that waits)
 * @kind: what kind of raid
 * @state: where it is
 * @name: the raid's name: the boss's, "Gate of Wayrest", "Raid on Wayrest"
 * @region: the region index of a boss site, -1 for a town site
 * @region_name: the region's name, "" for a town
 * @town: the town it is at or near
 * @room: the room it is fought in
 * @level: the level it was made for
 * @phase: the boss's phase, 1 .. 3
 * @wave: the wave of raiders that came, 0 .. @waves
 * @waves: the waves the raid sends
 * @participants: how many players it is scaled for now
 * @health_percent: the boss's health in percent (100 when it does not stand)
 * @next_spawn: the realm clock's seconds a waiting boss stirs at
 * @ends: the realm clock's seconds a gate collapses at, 0 none
 * @tagged_by: the account that hurt the raid's boss first, "" before
 * @defeats: how often the region's boss fell
 * @position: (array fixed-size=3): the site in @room's frame (outside:
 *   in the map pixel's fixed frame, lf_overworld_get_pixel_frame_origin(), as players report theirs);
 *   a gate's portal stands there
 * @plane_room: an Oblivion gate's plane ("dungeon:X,Y:plane-N"), "" when
 *   the gate is fought at its portal
 *
 * A snapshot of a raid or of a region's boss that waits.  Reference
 * counted; never changes.
 */
typedef struct {
	/*< private >*/
	gint         ref_count;
	/*< public >*/
	guint        id;
	LfRaidKind   kind;
	LfRaidState  state;
	gchar       *name;
	gint         region;
	gchar       *region_name;
	gchar       *town;
	gchar       *room;
	guint        level;
	guint        phase;
	guint        wave;
	guint        waves;
	guint        participants;
	guint        health_percent;
	guint64      next_spawn;
	guint64      ends;
	gchar       *tagged_by;
	guint        defeats;
	gdouble      position[3];
	gchar       *plane_room;
} LfRaid;

GType lf_raid_get_type(void) G_GNUC_CONST;
#define LF_TYPE_RAID (lf_raid_get_type())

/**
 * lf_raid_ref:
 * @self: a raid
 *
 * Returns: (transfer full): @self
 */
LfRaid *
lf_raid_ref(LfRaid *self);

/**
 * lf_raid_unref:
 * @self: (transfer full): a raid
 */
void
lf_raid_unref(LfRaid *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfRaid, lf_raid_unref)

/**
 * lf_raid_new:
 * @id: the raid's number
 * @kind: what kind of raid
 * @name: the raid's name
 * @room: the room it is fought in
 *
 * A snapshot as a player's game makes it from the realm's news (an
 * active raid, every other field at its default).
 *
 * Returns: (transfer full): the snapshot
 */
LfRaid *
lf_raid_new(
	guint        id,
	LfRaidKind   kind,
	const gchar *name,
	const gchar *room
);

/* --- pure rules --- */

/**
 * lf_server_raids_scale:
 * @kind: the kind of raid
 * @party_size: the players it is for
 * @out_health: (out): the health multiplier
 * @out_damage: (out): the damage multiplier
 *
 * How a raid's foes scale with the players who fight them: a world boss
 * as in lf_world_bosses_scale() (90 % more health and 10 % more damage per
 * player past the first) and a gate's or town's Daedra and raiders as in
 * lf_gates_scale() (70 % and 10 %), at most %LF_SERVER_RAIDS_MAX_SIZE
 * players count.
 */
void
lf_server_raids_scale(
	LfRaidKind  kind,
	guint       party_size,
	gdouble    *out_health,
	gdouble    *out_damage
);

/**
 * lf_server_raids_lockout_key:
 * @kind: the kind of raid
 * @region: the boss's region
 *
 * Returns: (transfer full): the key of the weekly lockout of a raid
 *   ("boss:<region>" for a world boss, "" for the kinds that are not locked)
 */
gchar *
lf_server_raids_lockout_key(
	LfRaidKind kind,
	gint       region
);

/**
 * lf_server_raids_make_mount:
 * @boss: the boss's name
 * @region: the boss's region
 * @out_coat: (out) (transfer none): the nick of the mount's #LfHorseCoat
 *
 * The mount a world boss may drop: "<First>'s Charger" (the first word of
 * the boss's name, at most 14 characters, so the whole fits a steed's
 * 24) in one of the rarest coats, the same for the same boss and region.
 *
 * Returns: (transfer full): the mount's name
 */
gchar *
lf_server_raids_make_mount(
	const gchar  *boss,
	gint          region,
	const gchar **out_coat
);

/* --- the realm's raids --- */

#define LF_TYPE_SERVER_RAIDS (lf_server_raids_get_type())
G_DECLARE_FINAL_TYPE(LfServerRaids, lf_server_raids, LF, SERVER_RAIDS, GObject)

/**
 * LfServerRaids:
 *
 * The realm's raids (owned by the #LfServer).  Signals:
 *
 * - #LfServerRaids::started (#LfRaid) when a raid stands;
 * - #LfServerRaids::phase (#LfRaid, the new phase) when a boss enters its
 *   second or third phase;
 * - #LfServerRaids::won (#LfRaid, the accounts paid, as a %NULL
 *   terminated array of strings) when a raid is won;
 * - #LfServerRaids::failed (#LfRaid) when a gate collapses or a town falls;
 * - #LfServerRaids::mount (account, the mount's name, #LfRaid) when a
 *   player won a mount.
 */

/**
 * LfServerRaids::started:
 * @self: the raids
 * @raid: the raid
 */

/**
 * LfServerRaids::phase:
 * @self: the raids
 * @raid: the raid
 * @phase: the phase the boss entered
 */

/**
 * LfServerRaids::won:
 * @self: the raids
 * @raid: the raid as it was won
 * @paid: (array zero-terminated=1) (element-type utf8): the accounts that
 *   were paid
 */

/**
 * LfServerRaids::failed:
 * @self: the raids
 * @raid: the raid as it was lost
 */

/**
 * LfServerRaids::mount:
 * @self: the raids
 * @account: the player
 * @mount: the mount's name
 * @raid: the raid
 */

/**
 * LfServerRaidLootFunc:
 * @raid: the raid that was won
 * @account: the player to roll for
 * @user_data: the data given to lf_server_raids_set_loot_func()
 *
 * Rolls a player's personal loot of a won raid.
 *
 * Returns: (transfer floating) (nullable): an `a(syuay)` of items (name,
 *   tier, value, state) as the plans of rooms hold them, or %NULL for none
 */
typedef GVariant *(*LfServerRaidLootFunc) (LfRaid      *raid,
                                           const gchar *account,
                                           gpointer     user_data);

/**
 * lf_server_get_raids:
 * @server: an #LfServer
 *
 * Returns: (transfer none): the realm's raids
 */
LfServerRaids *
lf_server_get_raids(LfServer *server);

/**
 * lf_server_raids_is_enabled:
 * @self: an #LfServerRaids
 *
 * Returns: the server key raids-enabled
 */
gboolean
lf_server_raids_is_enabled(LfServerRaids *self);

/**
 * lf_server_raids_add_site:
 * @self: an #LfServerRaids
 * @kind: what the site is for
 * @region: the region index of a boss site (0 .. 255; ignored for a town)
 * @region_name: the region's name (a boss site)
 * @town: the town the site is at or near
 * @room: the room key the raid is fought in (an exterior pixel, a
 *   dungeon, an interior: lf_online_room_key_parse())
 * @x: where the boss or the gate's portal stands
 * @y: its height
 * @z: its Z
 * @level: the level the raid is made for, 1 .. 100
 * @error: return location for a #GError
 *
 * Adds a site.  A boss site makes the region's boss timer (the first boss
 * stirs after a share of the interval, the same for the same region); a
 * region has one boss site, a town one town site.  A site added again
 * with the same region or town is refused.
 *
 * Returns: %TRUE when added; %LF_ERROR_INVALID_DATA for a bad room key,
 *   position, level or name or a taken region or town,
 *   %LF_ERROR_NOT_ALLOWED past %LF_SERVER_RAIDS_MAX_SITES
 */
gboolean
lf_server_raids_add_site(
	LfServerRaids   *self,
	LfRaidSiteKind   kind,
	gint             region,
	const gchar     *region_name,
	const gchar     *town,
	const gchar     *room,
	gdouble          x,
	gdouble          y,
	gdouble          z,
	guint            level,
	GError         **error
);

/**
 * lf_server_raids_check_sites:
 * @text: the text of the server key raids-sites
 * @error: return location for a #GError
 *
 * Checks the key's text without adding anything: entries separated by
 * semicolons, fields by bars: `boss|REGION|Region name|Town|ROOM|X|Y|Z|LEVEL`
 * and `town|Town|ROOM|X|Y|Z|LEVEL`.
 *
 * Returns: %TRUE when every entry is well formed; %LF_ERROR_CONFIG naming
 *   the entry otherwise
 */
gboolean
lf_server_raids_check_sites(
	const gchar  *text,
	GError      **error
);

/**
 * lf_server_raids_add_sites:
 * @self: an #LfServerRaids
 * @text: the text of the server key raids-sites
 * @error: return location for a #GError
 *
 * Adds the sites of @text (checked whole first: a bad entry adds none).
 *
 * Returns: %TRUE when added; %LF_ERROR_CONFIG otherwise
 */
gboolean
lf_server_raids_add_sites(
	LfServerRaids  *self,
	const gchar    *text,
	GError        **error
);

/**
 * lf_server_raids_get_site_count:
 * @self: an #LfServerRaids
 *
 * Returns: how many sites the realm has
 */
guint
lf_server_raids_get_site_count(LfServerRaids *self);

/**
 * lf_server_raids_set_loot_func:
 * @self: an #LfServerRaids
 * @func: (nullable) (scope notified): rolls a player's loot, %NULL for
 *   none
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 *
 * Sets how personal loot is rolled when a raid is won.  The default
 * pays gold, renown and (world bosses) the mount only.
 */
void
lf_server_raids_set_loot_func(
	LfServerRaids         *self,
	LfServerRaidLootFunc   func,
	gpointer               user_data,
	GDestroyNotify         destroy
);

/**
 * lf_server_raids_use_item_templates:
 * @self: an #LfServerRaids
 * @templates: (nullable): the realm's item templates, %NULL to stop
 *
 * Rolls loot from the realm's own item templates: one weapon or armour
 * piece a player (a world boss's or a captain's is rare, a gate's uncommon),
 * from lf_server_raids_set_loot_func()'s hook.  The templates are borrowed
 * for as long as they are set.
 */
void
lf_server_raids_use_item_templates(
	LfServerRaids        *self,
	LfItemTemplateTable  *templates
);

/**
 * lf_server_raids_list:
 * @self: an #LfServerRaids
 *
 * Returns: (transfer container) (element-type LfRaid): every active raid
 *   by id, then every waiting boss by region
 */
GPtrArray *
lf_server_raids_list(LfServerRaids *self);

/**
 * lf_server_raids_get:
 * @self: an #LfServerRaids
 * @id: a raid's number
 *
 * Returns: (transfer full) (nullable): the active raid
 */
LfRaid *
lf_server_raids_get(
	LfServerRaids *self,
	guint          id
);

/**
 * lf_server_raids_get_boss:
 * @self: an #LfServerRaids
 * @region: a region index
 *
 * Returns: (transfer full) (nullable): the region's boss, waiting or
 *   standing, %NULL for a region without a boss site
 */
LfRaid *
lf_server_raids_get_boss(
	LfServerRaids *self,
	gint           region
);

/**
 * lf_server_raids_stir_boss:
 * @self: an #LfServerRaids
 * @region: a region index
 * @error: return location for a #GError
 *
 * Makes the region's boss stand now (an administrator, tests), whatever
 * its timer says: it is announced and stands at its site.
 *
 * Returns: (transfer full) (nullable): the raid; %LF_ERROR_NOT_FOUND for
 *   a region without a boss site, %LF_ERROR_FAILED when its boss stands
 */
LfRaid *
lf_server_raids_stir_boss(
	LfServerRaids  *self,
	gint            region,
	GError        **error
);

/**
 * lf_server_raids_open_gate:
 * @self: an #LfServerRaids
 * @town: a town with a town site
 * @error: return location for a #GError
 *
 * Opens an Oblivion gate at the town now.  Only one gate or town raid
 * stands at a town at a time.
 *
 * Returns: (transfer full) (nullable): the raid; %LF_ERROR_NOT_FOUND for
 *   an unknown town, %LF_ERROR_FAILED when a raid stands there
 */
LfRaid *
lf_server_raids_open_gate(
	LfServerRaids  *self,
	const gchar    *town,
	GError        **error
);

/**
 * lf_server_raids_start_town_raid:
 * @self: an #LfServerRaids
 * @town: a town with a town site
 * @error: return location for a #GError
 *
 * Sends raiders against the town now.
 *
 * Returns: (transfer full) (nullable): the raid; errors as
 *   lf_server_raids_open_gate()
 */
LfRaid *
lf_server_raids_start_town_raid(
	LfServerRaids  *self,
	const gchar    *town,
	GError        **error
);

/**
 * lf_server_raids_get_boss_entity:
 * @self: an #LfServerRaids
 * @id: a raid's number
 *
 * Returns: the replicated entity id of the raid's boss (a world boss, a
 *   gate's warden, a town's captain) while it stands in a room that
 *   runs, 0 otherwise: what a client's attack names
 */
guint64
lf_server_raids_get_boss_entity(
	LfServerRaids *self,
	guint          id
);

/**
 * lf_server_raids_get_foe_count:
 * @self: an #LfServerRaids
 * @id: a raid's number
 *
 * Returns: how many foes of the raid are alive (the boss and its company)
 */
guint
lf_server_raids_get_foe_count(
	LfServerRaids *self,
	guint          id
);

/**
 * lf_server_raids_get_lockout_until:
 * @self: an #LfServerRaids
 * @account: an account
 * @kind: the kind of raid
 * @region: the boss's region
 *
 * Returns: the Unix time @account's lockout of the raid ends at, 0 when
 *   it is not locked out
 */
gint64
lf_server_raids_get_lockout_until(
	LfServerRaids *self,
	const gchar   *account,
	LfRaidKind     kind,
	gint           region
);

/**
 * lf_server_raids_has_mount:
 * @self: an #LfServerRaids
 * @account: an account
 * @region: a boss's region
 *
 * Returns: whether @account won the region's mount (it is won once)
 */
gboolean
lf_server_raids_has_mount(
	LfServerRaids *self,
	const gchar   *account,
	gint           region
);

/**
 * lf_server_raids_get_count:
 * @self: an #LfServerRaids
 * @kind: the kind of raid
 * @state: %LF_RAID_STATE_WON or %LF_RAID_STATE_FAILED
 *
 * Returns: how many raids of @kind ended in @state since the realm began
 *   (stored)
 */
guint
lf_server_raids_get_count(
	LfServerRaids *self,
	LfRaidKind     kind,
	LfRaidState    state
);

/**
 * lf_server_raids_set_world_source:
 * @self: an #LfServerRaids
 * @source: (nullable): the realm's own game data (its session source,
 *   the server key arena2), %NULL for none
 *
 * With the realm's game data the raids grow Oblivion planes for their
 * gates (raids-plane-blocks), wreck real buildings of the towns they
 * sack, set their sites on the ground and, when the administrator listed
 * no site (raids-sites), make the default sites from the world map: a
 * boss site in the wilderness near a town of every region and a town site
 * at every city.
 */
void
lf_server_raids_set_world_source(
	LfServerRaids         *self,
	LfServerSessionSource *source
);

/**
 * lf_server_raids_get_town_damage:
 * @self: an #LfServerRaids
 * @town: a town site's town
 * @out_wrecked: (out) (optional): its wrecked buildings
 * @out_casualties: (out) (optional): its dead not yet replaced
 *
 * Returns: %TRUE when the town carries damage of a lost raid
 */
gboolean
lf_server_raids_get_town_damage(
	LfServerRaids *self,
	const gchar   *town,
	guint         *out_wrecked,
	guint         *out_casualties
);

/**
 * lf_server_raids_get_owed:
 * @self: an #LfServerRaids
 * @account: an account
 *
 * Returns: the renown owed to @account for raids won while it was away
 *   (paid when it next comes), 0 for none
 */
gint
lf_server_raids_get_owed(
	LfServerRaids *self,
	const gchar   *account
);

/**
 * lf_server_raids_save_state:
 * @self: an #LfServerRaids
 *
 * Returns: (transfer full): the section's `a{sv}` (what the world record
 *   stores under %LF_SERVER_RAIDS_SECTION)
 */
GVariant *
lf_server_raids_save_state(LfServerRaids *self);

/**
 * lf_server_raids_restore_state:
 * @self: an #LfServerRaids
 * @state: (nullable): a state from lf_server_raids_save_state(); %NULL
 *   (a world record from before raids) gives the defaults
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; on %LF_ERROR_INVALID_DATA nothing changed
 */
gboolean
lf_server_raids_restore_state(
	LfServerRaids  *self,
	GVariant       *state,
	GError        **error
);

G_END_DECLS

#endif /* LF_SERVER_RAIDS_H */
