/*
 * lf-controller.h - controller families, the one-click setup and the pad's profile
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M21 (U21.1).  Wraps libregnum's LrgControllerMonitor for the game: which
 * family of pad is connected (Xbox 360 / One / Series, DualShock 4,
 * DualSense, DualSense Edge, Switch Pro, Steam Controller, the Steam Deck's
 * own controls and the Steam Frame's controllers), the button glyphs that
 * family prints, the "Use controller" preset (every pad binding of the
 * game, kept apart from the keyboard's) and its saving to the user's
 * configuration, the offer made when a pad first connects, rumble, and the
 * Steam Deck's handheld layout.  See docs/game/controller.org and the
 * controller section of docs/manual/controls.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_CONTROLLER_H
#define LF_CONTROLLER_H

#include <glib-object.h>
#include "lf-types.h"
#include "lf-enums.h"
#include "config/lf-config.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

#define LF_TYPE_CONTROLLER (lf_controller_get_type())

G_DECLARE_FINAL_TYPE(LfController, lf_controller, LF, CONTROLLER, GObject)

/**
 * LfController:
 *
 * Watches gamepad 0 of an #LrgInput.  Call lf_controller_poll() once per
 * frame: it detects the family again whenever the pad appears, changes or
 * goes away and emits #LfController::family-changed, and
 * #LfController::connected the first time a pad shows up while no
 * controller profile was applied (the game answers with the offer, see
 * lf_controller_offer()).
 *
 * `controller.family` forces a family ("auto" detects).  Tests and window
 * scripts stand a pad in with lf_controller_set_test_pad().
 */

/**
 * lf_controller_new:
 * @config: (transfer none): the configuration (`controller.*`, `controls.*`)
 * @source: (transfer none) (nullable): the libregnum input to watch (an
 *   #LrgInput: the real gamepad source, or an #LrgInputMock in tests);
 *   %NULL watches no pad (only the test pad of
 *   lf_controller_set_test_pad() then exists)
 *
 * Returns: (transfer full): a new #LfController
 */
LfController *
lf_controller_new(
	LfConfig *config,
	GObject  *source
);

/**
 * lf_controller_poll:
 * @self: an #LfController
 *
 * Reads the pad; emits the signals.
 *
 * Returns: %TRUE when the family changed
 */
gboolean
lf_controller_poll(LfController *self);

/**
 * lf_controller_get_family:
 * @self: an #LfController
 *
 * Returns: the family of the connected pad as of the last poll
 *   (`controller.family` applied), %LF_CONTROLLER_FAMILY_UNKNOWN while
 *   none is connected
 */
LfControllerFamily
lf_controller_get_family(LfController *self);

/**
 * lf_controller_is_connected:
 * @self: an #LfController
 *
 * Returns: %TRUE while a pad is connected
 */
gboolean
lf_controller_is_connected(LfController *self);

/**
 * lf_controller_get_name:
 * @self: an #LfController
 *
 * Returns: (transfer none) (nullable): the name the pad reports
 */
const gchar *
lf_controller_get_name(LfController *self);

/**
 * lf_controller_is_steam_deck:
 * @self: an #LfController
 *
 * Returns: %TRUE on a Steam Deck (the host, or a pad detected as the Deck)
 */
gboolean
lf_controller_is_steam_deck(LfController *self);

/**
 * lf_controller_set_pad_in_use:
 * @self: an #LfController
 * @in_use: whether the pad was the last device used
 *
 * The game says every frame whether the pad (not the keyboard or mouse)
 * is what the player last touched, so prompts on the HUD show the pad's
 * glyphs instead of the keyboard's keys.
 */
void
lf_controller_set_pad_in_use(
	LfController *self,
	gboolean      in_use
);

/**
 * lf_controller_get_pad_in_use:
 * @self: an #LfController
 *
 * Returns: %TRUE while a pad is connected and was the last device used
 */
gboolean
lf_controller_get_pad_in_use(LfController *self);

/**
 * lf_controller_set_test_pad:
 * @self: an #LfController
 * @family: the family to report
 * @connected: whether the pad is connected
 *
 * Replaces what the watched input reports with a made-up pad (window
 * scripts and tests; `lf.test.controller()`).  The signals fire at the
 * next lf_controller_poll().
 */
void
lf_controller_set_test_pad(
	LfController        *self,
	LfControllerFamily  family,
	gboolean             connected
);

/**
 * lf_controller_clear_test_pad:
 * @self: an #LfController
 *
 * Goes back to the watched input.
 */
void
lf_controller_clear_test_pad(LfController *self);

/**
 * lf_controller_attach_ui:
 * @self: an #LfController
 * @ui: (transfer none): the UI manager of the game
 *
 * Hangs @self on @ui so the front end's menus and the options window,
 * which only know the manager, find the controller
 * (lf_controller_get_for_ui()).
 */
void
lf_controller_attach_ui(
	LfController *self,
	LfUiManager  *ui
);

/**
 * lf_controller_get_for_ui:
 * @ui: an #LfUiManager
 *
 * Returns: (transfer none) (nullable): the controller attached to @ui
 */
LfController *
lf_controller_get_for_ui(LfUiManager *ui);

/* ------------------------------------------------------------------ */
/* glyphs                                                              */
/* ------------------------------------------------------------------ */

/**
 * lf_controller_key_label:
 * @family: the family whose glyphs to use
 * @key: an input key name: "PadA", "PadLeftStickUp", a chord such as
 *   "PadLB+PadA", or a keyboard key
 * @short_form: %TRUE for the labels of a small disc ("Cr" for Cross)
 *
 * What the player reads for @key: "A" or "Cross" for the bottom face
 * button, "LB + Cross" for a chord, "LS Up" for a stick direction.
 * Keyboard and mouse keys come back as lf_key_bindings_key_label() gives
 * them.
 *
 * Returns: (transfer full): the label
 */
gchar *
lf_controller_key_label(
	LfControllerFamily  family,
	const gchar         *key,
	gboolean             short_form
);

/**
 * lf_controller_ui_key_label:
 * @ui: the UI manager the game's controller is attached to
 * @key: an input key name
 * @short_form: %TRUE for the labels of a small disc
 *
 * The label of @key for the window the player looks at: a gamepad key
 * with the glyphs of the connected family (the generic Xbox labels
 * without a controller), any other key as lf_key_bindings_key_label().
 *
 * Returns: (transfer full): the label
 */
gchar *
lf_controller_ui_key_label(
	LfUiManager *ui,
	const gchar *key,
	gboolean     short_form
);

/**
 * lf_controller_ui_key_text:
 * @ui: the UI manager the game's controller is attached to
 * @key: an input key name
 *
 * The text the key lists show for @key (the options window's Keys page, the
 * key binding window): a gamepad key as the connected family's glyphs
 * ("Cross", "L1 + Square") while a pad is connected, else the key's own
 * name ("PadA", "PadLB+PadX") as the configuration writes it.
 *
 * Returns: (transfer full): the text
 */
gchar *
lf_controller_ui_key_text(
	LfUiManager *ui,
	const gchar *key
);

/**
 * lf_controller_get_button_glyph:
 * @self: an #LfController
 * @button: a graylib gamepad button code (GrlGamepadButton: 1 .. 4 the
 *   d-pad, 5 .. 8 the face buttons from the top clockwise, 9 .. 12 the
 *   shoulders and triggers, 13 .. 15 View, Guide, Menu, 16 and 17 the stick
 *   clicks)
 *
 * Returns: (transfer none): the label the connected family prints on
 *   @button ("Cross", "L1", ...; the generic labels without a pad,
 *   "Unknown" for a code that is no button)
 */
const gchar *
lf_controller_get_button_glyph(
	LfController *self,
	gint          button
);

/**
 * lf_controller_family_get_nick:
 * @family: a #LfControllerFamily
 *
 * Returns: (transfer none): the nick ("xbox-series", "dualsense", ...)
 */
const gchar *
lf_controller_family_get_nick(LfControllerFamily family);

/**
 * lf_controller_family_get_display_name:
 * @family: a #LfControllerFamily
 *
 * Returns: (transfer none): "DualSense", "Steam Deck", "Xbox Series controller", ...
 */
const gchar *
lf_controller_family_get_display_name(LfControllerFamily family);

/**
 * lf_controller_family_from_nick:
 * @nick: a nick
 * @family: (out): the family
 *
 * Returns: %TRUE when @nick names a family
 */
gboolean
lf_controller_family_from_nick(
	const gchar        *nick,
	LfControllerFamily *family
);

/**
 * lf_controller_family_is_playstation:
 * @family: a #LfControllerFamily
 *
 * Returns: %TRUE for the DualShock 4, DualSense and DualSense Edge
 */
gboolean
lf_controller_family_is_playstation(LfControllerFamily family);

/**
 * lf_controller_get_prompt_line:
 * @self: an #LfController
 *
 * The line of prompts the game shows along the bottom while a window is
 * open and the pad was used last: "Cross Select   Circle Back   L1 / R1
 * Tabs", with the connected family's glyphs.
 *
 * Returns: (transfer full): the line
 */
gchar *
lf_controller_get_prompt_line(LfController *self);

/**
 * lf_controller_get_keyboard_hint:
 * @self: an #LfController
 *
 * The hint shown while a text field has the focus on a pad: where the
 * on-screen keyboard is.  Only the Steam families have one (Steam
 * button + X); `controller.keyboard-hint` switches it off.
 *
 * Returns: (transfer none) (nullable): the hint, %NULL when none applies
 */
const gchar *
lf_controller_get_keyboard_hint(LfController *self);

/* ------------------------------------------------------------------ */
/* the preset                                                          */
/* ------------------------------------------------------------------ */

/**
 * lf_controller_preset_get_actions:
 *
 * The input actions the "Use controller" preset binds, as a
 * %NULL-terminated array (the world's actions, the action bar slots and
 * pages, and the window navigation).  Sticks are not listed: the left
 * stick walks and the right stick looks through #LfControls whatever the
 * bindings say.
 *
 * Returns: (transfer none): the action names
 */
const gchar * const *
lf_controller_preset_get_actions(void);

/**
 * lf_controller_preset_get_keys:
 * @family: the family
 * @action: an action from lf_controller_preset_get_actions()
 *
 * The pad's keys the preset gives @action ("PadA", "PadLB+PadUp").
 *
 * Returns: (transfer full) (nullable) (array zero-terminated=1): the key
 *   names, %NULL for an action the preset does not bind
 */
gchar **
lf_controller_preset_get_keys(
	LfControllerFamily  family,
	const gchar         *action
);

/**
 * lf_controller_apply_preset:
 * @config: the configuration to bind in
 * @family: the family to set up for (%LF_CONTROLLER_FAMILY_UNKNOWN and
 *   the generic family use the Xbox layout)
 * @save: whether to write the result to the user's configuration file
 * @error: return location for a #GError
 *
 * The one-click setup.  For every action of the preset the pad's keys
 * (keys naming a gamepad input, see lf_key_bindings_key_is_gamepad()) are
 * replaced by the preset's and the keyboard's and mouse's are left alone;
 * any other action holding one of the same pad keys loses it, so no
 * button does two things.  `controls.enable-controller` and
 * `controller.vibration` go on, `controller.profile` records @family's
 * nick and `controller.offered` is set.  Bindings the player made for
 * other actions stay.
 *
 * With @save the changed options and bindings (and nothing else: command
 * line overrides of this run are not written) go into the user's YAML
 * file; a file that does not parse is never overwritten and the call
 * fails with the preset still applied in memory.
 *
 * Returns: %TRUE when applied (and saved, with @save)
 */
gboolean
lf_controller_apply_preset(
	LfConfig            *config,
	LfControllerFamily  family,
	gboolean             save,
	GError             **error
);

/**
 * lf_controller_clear_preset:
 * @config: the configuration
 * @save: whether to write the result to the user's configuration file
 * @error: return location for a #GError
 *
 * Takes the pad back to the engine's defaults: the pad keys of the
 * preset's actions return to what a fresh configuration binds (the
 * window pointer and navigation buttons), the keyboard's stay, and
 * `controller.profile` is emptied.
 *
 * Returns: %TRUE when cleared (and saved, with @save)
 */
gboolean
lf_controller_clear_preset(
	LfConfig  *config,
	gboolean   save,
	GError   **error
);

/**
 * lf_controller_get_profile:
 * @config: the configuration
 *
 * Returns: (transfer full) (nullable): the nick of the family whose
 *   preset is applied, %NULL when none
 */
gchar *
lf_controller_get_profile(LfConfig *config);

/**
 * lf_controller_save_profile:
 * @config: the configuration
 * @error: return location for a #GError
 *
 * Writes the controller profile (the preset's bindings and the
 * `controller.*` options) into the user's YAML file; see
 * lf_controller_apply_preset().
 *
 * Returns: %TRUE when saved
 */
gboolean
lf_controller_save_profile(
	LfConfig  *config,
	GError   **error
);

/**
 * lf_controller_apply_for_pad:
 * @self: an #LfController
 * @error: return location for a #GError
 *
 * lf_controller_apply_preset() for the connected pad's family, saved:
 * what the options window's, the menus' and the offer's "Use controller"
 * do.  Fails with %LF_ERROR_NOT_FOUND while no pad is connected.
 *
 * Returns: %TRUE when applied
 */
gboolean
lf_controller_apply_for_pad(
	LfController  *self,
	GError       **error
);

/* ------------------------------------------------------------------ */
/* the offer                                                           */
/* ------------------------------------------------------------------ */

/**
 * lf_controller_should_offer:
 * @self: an #LfController
 *
 * Returns: %TRUE while a pad is connected, `controller.offer` is on, the
 *   offer was never made (`controller.offered`) and no profile is applied
 */
gboolean
lf_controller_should_offer(LfController *self);

/**
 * lf_controller_offer:
 * @self: an #LfController
 * @ui: the UI manager whose message box asks
 *
 * Asks "A DualSense controller was found.  Set it up for librefall?" in
 * the message box (Yes / No).  Either answer sets `controller.offered`
 * and saves it, so the question is asked once; Yes applies the preset
 * (lf_controller_apply_for_pad()).  Does nothing unless
 * lf_controller_should_offer().
 *
 * Returns: %TRUE when the box was queued
 */
gboolean
lf_controller_offer(
	LfController *self,
	LfUiManager  *ui
);

/* ------------------------------------------------------------------ */
/* rumble                                                              */
/* ------------------------------------------------------------------ */

/**
 * lf_controller_rumble:
 * @self: an #LfController
 * @intensity: 0 .. 1, scaled by `controller.vibration-strength`
 * @duration_ms: how long
 *
 * Rumbles the connected pad when `controller.vibration` is on (see
 * #LrgControllerRumble: Linux force feedback; pads Steam owns do not
 * take it).  A pad that cannot rumble is remembered and not asked again.
 *
 * Returns: %TRUE when a rumble started
 */
gboolean
lf_controller_rumble(
	LfController *self,
	gdouble       intensity,
	guint         duration_ms
);

/**
 * lf_controller_handle_damage:
 * @self: an #LfController
 * @event: an %LF_HOOK_DAMAGE_APPLIED event
 *
 * Rumbles for a hit the player took (strength by the share of the maximum
 * health lost) or landed (short and light).  Connected to the hook by
 * the game.
 *
 * Returns: %TRUE when a rumble started
 */
gboolean
lf_controller_handle_damage(
	LfController *self,
	LfHookEvent  *event
);

/* ------------------------------------------------------------------ */
/* the Steam Deck                                                      */
/* ------------------------------------------------------------------ */

/**
 * lf_controller_apply_deck_layout:
 * @config: the configuration
 * @steam_deck: whether this is a Steam Deck (lf_controller_is_steam_deck_host())
 *
 * The handheld defaults: with `controller.steam-deck-layout` on and
 * @steam_deck, `video.width` x `video.height` still 1280x720 become the
 * Deck's own 1280x800 (the 320x200 classic screen fits it exactly four
 * times, so the interface scale picks 4) and `ui.hud-text-scale` still
 * 1 becomes 1.25.  Only values still at their defaults change, in memory
 * (the saved file is not touched).
 *
 * Returns: %TRUE when anything changed
 */
gboolean
lf_controller_apply_deck_layout(
	LfConfig *config,
	gboolean  steam_deck
);

/**
 * lf_controller_is_steam_deck_host:
 *
 * Returns: %TRUE on a Steam Deck (SteamDeck=1 or the Deck's DMI name)
 */
gboolean
lf_controller_is_steam_deck_host(void);

G_END_DECLS

#endif /* LF_CONTROLLER_H */
