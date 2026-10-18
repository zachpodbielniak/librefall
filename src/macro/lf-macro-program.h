/*
 * lf-macro-program.h - a macro body read into lines and conditions
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.3.  The language of macro bodies, after World of
 * Warcraft's:
 *
 *   #showtooltip Fireball          directives (#showtooltip, #runtime)
 *   /cast [combat,nomod] Fireball; [mod:shift] Heal; Light
 *   /equipset [nocombat] Travel
 *   /run while not lf.cancelled() do   a script line; the lines after it
 *     lf.ui.cast("Heal")              that do not start with "/" or "#"
 *     lf.wait(2)                      continue it
 *   end
 *
 * A command line holds alternatives separated by ";", each an optional
 * set of condition groups ("[a,b] [c]": a and b, or c) and an argument;
 * lf_macro_program_select() returns the argument of the first
 * alternative whose conditions hold for an #LfMacroState.  Conditions:
 * combat, mod[:shift/ctrl/alt], exists, dead, harm, help, indoors,
 * outdoors, dungeon, swimming, stealth, mounted, casting, each with a
 * "no" form (nocombat, nomod:shift), and the unit of a group
 * ("@target", "@player", "target=player") for exists, dead, harm and
 * help (the target by default).  M16 (U16.4) adds the group's
 * conditions: party (in a party or a raid group), group[:party/raid],
 * raid, leader, follow (following a member), member (the unit is in the
 * player's group), and named units ("@Brienne", "target=Brienne",
 * "@party2") which an #LfMacroUnitFunc resolves.  See
 * docs/ui/macros.org and docs/online/multiboxing.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MACRO_PROGRAM_H
#define LF_MACRO_PROGRAM_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_MACRO_MOD_SHIFT:
 *
 * #LfMacroState.modifiers bit: a Shift key is held.
 */
#define LF_MACRO_MOD_SHIFT (1u << 0)

/**
 * LF_MACRO_MOD_CTRL:
 *
 * #LfMacroState.modifiers bit: a Control key is held.
 */
#define LF_MACRO_MOD_CTRL (1u << 1)

/**
 * LF_MACRO_MOD_ALT:
 *
 * #LfMacroState.modifiers bit: an Alt key is held.
 */
#define LF_MACRO_MOD_ALT (1u << 2)

/**
 * LfMacroState:
 * @combat: a living hostile foe is near (Daggerfall's "enemies nearby")
 * @modifiers: %LF_MACRO_MOD_SHIFT, %LF_MACRO_MOD_CTRL, %LF_MACRO_MOD_ALT
 * @indoors: in a building or a dungeon
 * @dungeon: in a dungeon
 * @swimming: in water
 * @stealth: sneaking
 * @mounted: riding a horse or a cart
 * @casting: a spell cast is in progress
 * @player_dead: the player is dead
 * @target_exists: the macro's target exists
 * @target_dead: it is dead
 * @target_hostile: it is hostile
 * @in_group: the player is in an online party or raid group (M16)
 * @in_raid: the group is a raid group (M16)
 * @group_leader: the player leads its group (M16)
 * @following: the player follows a member (`/follow`, M16)
 * @target_member: the target is a member of the player's group (the
 *   party target, M16)
 *
 * What macro conditions are evaluated against; #LfMacroRunner fills it
 * from the session, tests fill it by hand.
 */
typedef struct {
	gboolean combat;
	guint    modifiers;
	gboolean indoors;
	gboolean dungeon;
	gboolean swimming;
	gboolean stealth;
	gboolean mounted;
	gboolean casting;
	gboolean player_dead;
	gboolean target_exists;
	gboolean target_dead;
	gboolean target_hostile;
	gboolean in_group;
	gboolean in_raid;
	gboolean group_leader;
	gboolean following;
	gboolean target_member;
} LfMacroState;

GType lf_macro_state_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MACRO_STATE (lf_macro_state_get_type())

/**
 * lf_macro_state_copy:
 * @state: an #LfMacroState
 *
 * Returns: (transfer full): a copy
 */
LfMacroState *
lf_macro_state_copy(const LfMacroState *state);

/**
 * lf_macro_state_free:
 * @state: (nullable): an #LfMacroState
 */
void
lf_macro_state_free(LfMacroState *state);

/**
 * LfMacroUnitState:
 * @exists: the unit is there (a member: online)
 * @dead: it is dead
 * @hostile: it is hostile (members never are)
 * @member: it is a member of the player's group
 *
 * What the conditions of a group see of a named unit ("@Brienne",
 * "target=Brienne", "@party2"), as an #LfMacroUnitFunc reports it.
 */
typedef struct {
	gboolean exists;
	gboolean dead;
	gboolean hostile;
	gboolean member;
} LfMacroUnitState;

GType lf_macro_unit_state_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MACRO_UNIT_STATE (lf_macro_unit_state_get_type())

/**
 * lf_macro_unit_state_copy:
 * @state: an #LfMacroUnitState
 *
 * Returns: (transfer full): a copy
 */
LfMacroUnitState *
lf_macro_unit_state_copy(const LfMacroUnitState *state);

/**
 * lf_macro_unit_state_free:
 * @state: (nullable): an #LfMacroUnitState
 */
void
lf_macro_unit_state_free(LfMacroUnitState *state);

/**
 * LfMacroUnitFunc:
 * @unit: a unit name as the macro wrote it ("Brienne", "party2")
 * @select: %TRUE when a command makes @unit the target (`/target
 *   Brienne`), %FALSE when only conditions look at it
 * @out_state: (out caller-allocates): what the conditions see
 * @user_data: (closure): the data given with the function
 *
 * Resolves a named unit (M16: the members of the player's group).
 *
 * Returns: %TRUE when @unit names something the function knows (then
 *   @out_state is filled, and with @select it became the target); %FALSE
 *   leaves the unit unknown: it does not exist
 */
typedef gboolean (*LfMacroUnitFunc)(const gchar      *unit,
                                    gboolean          select,
                                    LfMacroUnitState *out_state,
                                    gpointer          user_data);

/**
 * LfMacroProgram:
 *
 * A reference-counted, immutable parsed macro body.
 */
typedef struct _LfMacroProgram LfMacroProgram;

GType lf_macro_program_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MACRO_PROGRAM (lf_macro_program_get_type())

/**
 * lf_macro_program_parse:
 * @body: a macro body
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the program; %NULL with
 *   %LF_ERROR_INVALID_DATA naming the line for a text line outside a
 *   script, an unknown condition, an unclosed "[", an empty command
 */
LfMacroProgram *
lf_macro_program_parse(
	const gchar  *body,
	GError      **error
);

/**
 * lf_macro_program_ref:
 * @program: an #LfMacroProgram
 *
 * Returns: (transfer full): @program
 */
LfMacroProgram *
lf_macro_program_ref(LfMacroProgram *program);

/**
 * lf_macro_program_unref:
 * @program: (transfer full): an #LfMacroProgram
 */
void
lf_macro_program_unref(LfMacroProgram *program);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfMacroProgram, lf_macro_program_unref)

/**
 * lf_macro_program_get_line_count:
 * @program: an #LfMacroProgram
 *
 * Returns: the command lines (directives and continuation lines are not
 *   lines of their own)
 */
guint
lf_macro_program_get_line_count(const LfMacroProgram *program);

/**
 * lf_macro_program_get_command:
 * @program: an #LfMacroProgram
 * @line: a line index
 *
 * Returns: (transfer none) (nullable): the line's command, lower case,
 *   without the slash ("cast")
 */
const gchar *
lf_macro_program_get_command(
	const LfMacroProgram *program,
	guint                 line
);

/**
 * lf_macro_program_get_source_line:
 * @program: an #LfMacroProgram
 * @line: a line index
 *
 * Returns: the line's number in the body, from 1
 */
guint
lf_macro_program_get_source_line(
	const LfMacroProgram *program,
	guint                 line
);

/**
 * lf_macro_program_is_script:
 * @program: an #LfMacroProgram
 * @line: a line index
 *
 * Returns: %TRUE for `/run` and `/script` lines: their argument is code
 *   (no conditions, no ";" alternatives; continuation lines joined with
 *   newlines)
 */
gboolean
lf_macro_program_is_script(
	const LfMacroProgram *program,
	guint                 line
);

/**
 * lf_macro_program_get_alternative_count:
 * @program: an #LfMacroProgram
 * @line: a line index
 *
 * Returns: the line's alternatives (1 for a script line)
 */
guint
lf_macro_program_get_alternative_count(
	const LfMacroProgram *program,
	guint                 line
);

/**
 * lf_macro_program_select:
 * @program: an #LfMacroProgram
 * @line: a line index
 * @state: what the conditions see
 *
 * Returns: (transfer none) (nullable): the argument of the line's first
 *   alternative whose conditions hold ("" for none given), %NULL when no
 *   alternative's conditions hold (the line does nothing)
 */
const gchar *
lf_macro_program_select(
	const LfMacroProgram *program,
	guint                 line,
	const LfMacroState   *state
);

/**
 * lf_macro_program_select_unit:
 * @program: an #LfMacroProgram
 * @line: a line index
 * @state: what the conditions see
 * @func: (scope call) (closure user_data) (nullable): resolves named
 *   units, %NULL: named units do not exist
 * @user_data: data for @func
 * @out_unit: (out) (optional) (transfer none) (nullable): the unit of the
 *   condition group that held: %NULL for none given (or no groups),
 *   "target", "player", or a name as written ("Brienne")
 *
 * lf_macro_program_select() with named units: a group whose unit is a
 * name ("[@Brienne,help]") asks @func once what the name is.
 *
 * Returns: (transfer none) (nullable): as lf_macro_program_select()
 */
const gchar *
lf_macro_program_select_unit(
	const LfMacroProgram  *program,
	guint                  line,
	const LfMacroState    *state,
	LfMacroUnitFunc        func,
	gpointer               user_data,
	const gchar          **out_unit
);

/**
 * lf_macro_program_get_directive:
 * @program: an #LfMacroProgram
 * @name: a directive name without the "#" ("showtooltip", "runtime")
 *
 * Returns: (transfer none) (nullable): the directive's argument ("" when
 *   given without one), %NULL when the body has none
 */
const gchar *
lf_macro_program_get_directive(
	const LfMacroProgram *program,
	const gchar          *name
);

/**
 * lf_macro_program_describe:
 * @program: an #LfMacroProgram
 *
 * Returns: (transfer full): a canonical text form of the program, one
 *   line per command (for logs and tests): `cast [combat,nomod] Fireball; Heal`
 */
gchar *
lf_macro_program_describe(const LfMacroProgram *program);

G_END_DECLS

#endif /* LF_MACRO_PROGRAM_H */
