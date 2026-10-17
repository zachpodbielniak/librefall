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
 * help (the target by default).  See docs/ui/macros.org.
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
