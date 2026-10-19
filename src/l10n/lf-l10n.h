/*
 * lf-l10n.h - localization: the engine's string table, the language
 * setting and Daggerfall Unity translation packs
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M9 (U9.6).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_L10N_H
#define LF_L10N_H

#include <glib-object.h>
#include "lf-types.h"
#include "config/lf-config.h"
#include "formats/lf-book-file.h"
#include "formats/lf-namegen-file.h"

G_BEGIN_DECLS

/**
 * LF_L10N_ENGINE_TABLE:
 *
 * The string table (collection) of librefall's own text.  Its keys are
 * the English strings themselves; a translation pack translates them in
 * `Text/Librefall_Strings.csv`.
 */
#define LF_L10N_ENGINE_TABLE "Librefall_Strings"

/**
 * LF_L10N_RSC_TABLE:
 *
 * Daggerfall Unity's collection of TEXT.RSC records (`Internal_RSC`),
 * keyed by record id, in Daggerfall Unity's RSC markup.
 */
#define LF_L10N_RSC_TABLE "Internal_RSC"

/**
 * LF_L10N_DEFAULT_LANGUAGE:
 *
 * The language of the built-in table.
 */
#define LF_L10N_DEFAULT_LANGUAGE "en"

/**
 * LF_L10N_AUTO_LANGUAGE:
 *
 * The `ui.language` value that follows the environment (`LANGUAGE`,
 * `LC_ALL`, `LC_MESSAGES`, `LANG`).
 */
#define LF_L10N_AUTO_LANGUAGE "auto"

/**
 * LF_L10N_FONT_COUNT:
 *
 * The classic fonts a pack may give fallback faces for
 * (`Fonts/FONT0000-SDF.ttf` .. `FONT0004-SDF.ttf`).
 */
#define LF_L10N_FONT_COUNT (5)

/**
 * LF_TR:
 * @s: an English string literal
 *
 * Translates @s now (lf_tr()) and marks it for the built-in table.  Use
 * it for format strings and text that is composed or wrapped before it
 * is drawn.
 */
#define LF_TR(s) lf_tr(s)

/**
 * LF_TRN:
 * @s: the English singular, a string literal
 * @p: the English plural, a string literal
 * @n: the count
 *
 * Translates a counted string (lf_tr_plural()) and marks it.
 */
#define LF_TRN(s, p, n) lf_tr_plural((s), (p), (n))

/**
 * LF_N:
 * @s: an English string literal
 *
 * Only marks @s for the built-in table and evaluates to it.  Whole
 * strings drawn through the UI skin are translated when they are drawn
 * (lf_ui_skin_draw_text()), so labels set once follow a language
 * switch at once.
 */
#define LF_N(s) s

#define LF_TYPE_L10N (lf_l10n_get_type())

G_DECLARE_FINAL_TYPE(LfL10n, lf_l10n, LF, L10N, GObject)

/**
 * LfL10n:
 *
 * The localization state: the resolved language, the built-in English
 * table of the engine's strings and the loaded translation pack.  A
 * pack is a directory laid out like Daggerfall Unity's
 * `StreamingAssets`: `Text/NAME.csv` string tables (`Key,Value`; each file
 * is a collection named after it: `Internal_Strings`, `Internal_RSC`,
 * ..., and librefall's own `Librefall_Strings`),
 * `Text/Books/BOKnnnnn-LOC.txt` books, `Text/Quests/NAME-LOC.txt` quest
 * text, `Text/NameGen.txt` name banks and `Fonts/FONT000n-SDF.ttf`
 * (or `.otf`) faces for characters the classic fonts lack.
 *
 * Lookups never fail: a missing translation is the English text.  The
 * strings lf_l10n_translate() returns are interned, so they stay valid
 * after a language switch.  The "changed" signal fires after every
 * load.
 */

/**
 * lf_l10n_new:
 *
 * Returns: (transfer full): a new English #LfL10n without a pack
 */
LfL10n *
lf_l10n_new(void);

/**
 * lf_l10n_get_default:
 *
 * Gets the process-wide instance the UI and the game text use, creating
 * it (English, no pack) on first use.
 *
 * Returns: (transfer none): the default #LfL10n
 */
LfL10n *
lf_l10n_get_default(void);

/**
 * lf_l10n_peek_default:
 *
 * Returns: (transfer none) (nullable): the default #LfL10n, or %NULL
 *   when nothing created it yet (readers use this so they never create
 *   localization state)
 */
LfL10n *
lf_l10n_peek_default(void);

/**
 * lf_l10n_attach_vfs:
 * @self: an #LfL10n
 * @vfs: (nullable): the game's VFS, %NULL to forget it
 *
 * G7: translation packs inside mods and bundles.  With a VFS attached,
 * every overlay (a mod's `data/`, a .dfmod bundle) may hold
 * `Translations/CODE/Text/Librefall_Strings.csv`; the rows of the
 * language's file (its base language's first) are merged into the engine
 * strings at every load, mods in load order, under the player's own pack
 * (`ui.translation-pack`), which wins.  A weak reference is kept.  Call
 * lf_l10n_reload() after mods were mounted or unmounted.
 */
void
lf_l10n_attach_vfs(
	LfL10n *self,
	LfVfs  *vfs
);

/**
 * lf_l10n_reload:
 * @self: an #LfL10n
 * @error: return location for a #GError, or %NULL
 *
 * Repeats the last lf_l10n_load() (same language and pack), so the mods
 * mounted since contribute their strings.  Nothing to do before the first
 * load.  Emits "changed".
 *
 * Returns: %TRUE on success
 */
gboolean
lf_l10n_reload(
	LfL10n  *self,
	GError **error
);

/**
 * lf_l10n_load:
 * @self: an #LfL10n
 * @language: (nullable): a language code ("de", "pt_BR"),
 *   %LF_L10N_AUTO_LANGUAGE or %NULL (the same)
 * @pack_dir: (nullable) (type filename): a translation pack directory
 *   (the folder holding `Text/`, the `Text` folder itself or a
 *   `StreamingAssets` folder), or %NULL to look for an installed pack
 *   of the language under `$XDG_DATA_HOME/librefall/translations/CODE`
 * @error: return location for a #GError, or %NULL
 *
 * Resolves the language and loads its pack.  "auto" takes the first of
 * the environment's languages that has an installed pack, else the
 * first environment language, else "en".  An explicit @pack_dir that is
 * missing or is not a pack, or a pack table that does not parse, is an
 * error and leaves the current state unchanged.  A language without a
 * pack runs in English.  Emits "changed" on success.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_l10n_load(
	LfL10n       *self,
	const gchar  *language,
	const gchar  *pack_dir,
	GError      **error
);

/**
 * lf_l10n_reset:
 * @self: an #LfL10n
 *
 * Drops the pack and returns to English.  Emits "changed".
 */
void
lf_l10n_reset(LfL10n *self);

/**
 * lf_l10n_apply_config:
 * @self: an #LfL10n
 * @config: the configuration
 * @error: return location for a #GError, or %NULL
 *
 * Loads `ui.language` and `ui.translation-pack` (lf_l10n_load()) and
 * takes `ui.fallback-font`.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_l10n_apply_config(
	LfL10n    *self,
	LfConfig  *config,
	GError   **error
);

/**
 * lf_l10n_bind_config:
 * @self: an #LfL10n
 * @config: the configuration
 *
 * Re-applies the configuration whenever `ui.language`,
 * `ui.translation-pack` or `ui.fallback-font` change (the options
 * window, `lf.config_set`, a C config), so the language switches at
 * run time.  A failing re-load is logged and keeps the previous state.
 * The handlers go with @self.
 */
void
lf_l10n_bind_config(
	LfL10n   *self,
	LfConfig *config
);

/**
 * lf_l10n_get_language:
 * @self: an #LfL10n
 *
 * Returns: the resolved language code ("en" without a pack unless a
 *   language was asked for)
 */
const gchar *
lf_l10n_get_language(LfL10n *self);

/**
 * lf_l10n_get_pack_path:
 * @self: an #LfL10n
 *
 * Returns: (nullable) (type filename): the loaded pack's directory, or
 *   %NULL
 */
const gchar *
lf_l10n_get_pack_path(LfL10n *self);

/**
 * lf_l10n_has_pack:
 * @self: an #LfL10n
 *
 * Returns: %TRUE when a translation pack is loaded
 */
gboolean
lf_l10n_has_pack(LfL10n *self);

/**
 * lf_l10n_list_collections:
 * @self: an #LfL10n
 *
 * Returns: (transfer full): the names of the pack's string tables,
 *   sorted
 */
GStrv
lf_l10n_list_collections(LfL10n *self);

/**
 * lf_l10n_lookup:
 * @self: an #LfL10n
 * @collection: a string table name ("Internal_Strings"; any case)
 * @key: a key of that table
 *
 * Looks a key up in the pack.
 *
 * Returns: (nullable): the pack's text, or %NULL when the pack has
 *   none (the caller keeps its own text)
 */
const gchar *
lf_l10n_lookup(
	LfL10n      *self,
	const gchar *collection,
	const gchar *key
);

/**
 * lf_l10n_translate:
 * @self: an #LfL10n
 * @english: an English engine string
 *
 * Translates one of the engine's strings through the pack's
 * %LF_L10N_ENGINE_TABLE.  A translation whose printf conversions differ
 * from the English string's (other conversions, another order, `%n`,
 * `*` widths or positional arguments) is refused once with a warning,
 * so a pack cannot break a format string.
 *
 * Returns: (transfer none): the interned translation, or @english
 */
const gchar *
lf_l10n_translate(
	LfL10n      *self,
	const gchar *english
) G_GNUC_FORMAT(2);

/**
 * lf_l10n_translate_plural:
 * @self: an #LfL10n
 * @singular: the English singular
 * @plural: the English plural
 * @n: the count
 *
 * Translates a counted string: the pack's `SINGULAR#one`,
 * `SINGULAR#few`, ... rows chosen by the language's plural rule
 * (lrg_plural_rule_for_language()), else English (@singular for 1,
 * @plural otherwise).  Conversions are checked as in
 * lf_l10n_translate().
 *
 * Returns: (transfer none): the interned text
 */
const gchar *
lf_l10n_translate_plural(
	LfL10n      *self,
	const gchar *singular,
	const gchar *plural,
	gulong       n
) G_GNUC_FORMAT(2) G_GNUC_FORMAT(3);

/**
 * lf_l10n_get_rsc_tokens:
 * @self: an #LfL10n
 * @id: a TEXT.RSC record id
 *
 * The pack's replacement of a TEXT.RSC record (%LF_L10N_RSC_TABLE),
 * converted from Daggerfall Unity's markup
 * (lf_text_rsc_tokens_from_markup()).  lf_text_rsc_get_tokens() uses it
 * for the default instance, as Daggerfall Unity reads every record
 * through its string tables.
 *
 * Returns: (transfer full) (element-type LfTextToken) (nullable): the
 *   tokens, or %NULL when the pack does not replace the record
 */
GPtrArray *
lf_l10n_get_rsc_tokens(
	LfL10n *self,
	guint   id
);

/**
 * lf_l10n_open_book:
 * @self: an #LfL10n
 * @id: a book id (BOKnnnnn.TXT)
 * @error: return location for a #GError, or %NULL
 *
 * Opens the pack's `Text/Books/BOKnnnnn-LOC.txt`
 * (lf_book_file_new_from_localized()).  Daggerfall Unity prefers a
 * localized book over the classic file; lf_book_catalog_open() does the
 * same.
 *
 * Returns: (transfer full) (nullable): the book, or %NULL (without an
 *   error when the pack has no such book)
 */
LfBookFile *
lf_l10n_open_book(
	LfL10n  *self,
	gint     id,
	GError **error
);

/**
 * lf_l10n_get_quest_text:
 * @self: an #LfL10n
 * @quest: a quest name ("S0000011", "$CUREVAM")
 *
 * Returns: (transfer full) (nullable): the contents of the pack's
 *   `Text/Quests/NAME-LOC.txt` (lf_quest_apply_localized()), or %NULL
 */
gchar *
lf_l10n_get_quest_text(
	LfL10n      *self,
	const gchar *quest
);

/**
 * lf_l10n_get_namegen:
 * @self: an #LfL10n
 *
 * The pack's `Text/NameGen.txt` name banks
 * (lf_namegen_file_new_from_dfu_json()), loaded with the pack.  Every
 * place that reads NAMEGEN.DAT prefers it.
 *
 * Returns: (transfer none) (nullable): the name banks, or %NULL
 */
LfNamegenFile *
lf_l10n_get_namegen(LfL10n *self);

/**
 * lf_l10n_localize_namegen:
 * @self: an #LfL10n
 * @classic: (nullable): the NAMEGEN.DAT banks
 *
 * The name banks the game should use: @classic with the pack's banks
 * laid over it (lf_namegen_file_new_overlay()), the pack's alone when
 * @classic is %NULL, else @classic.
 *
 * Returns: (transfer full) (nullable): the name banks
 */
LfNamegenFile *
lf_l10n_localize_namegen(
	LfL10n        *self,
	LfNamegenFile *classic
);

/**
 * lf_l10n_set_fallback_font:
 * @self: an #LfL10n
 * @path: (nullable) (type filename): a TTF/OTF font for characters the
 *   classic fonts lack, or %NULL to search the system
 *
 * Sets `ui.fallback-font`.
 */
void
lf_l10n_set_fallback_font(
	LfL10n      *self,
	const gchar *path
);

/**
 * lf_l10n_get_fallback_font:
 * @self: an #LfL10n
 * @font_index: the classic font (0 .. %LF_L10N_FONT_COUNT - 1)
 *
 * The font the classic skin draws missing characters of FONT000n with:
 * the pack's `Fonts/FONT000n-SDF.ttf` / `.otf`, else
 * `ui.fallback-font`, else, while a pack is loaded, an installed free
 * font found through fontconfig or the font directories
 * (lrg_font_atlas_find_system_font(), searched once per pack).  Without
 * a pack or an explicit font the classic fonts stay alone.
 *
 * Returns: (nullable) (type filename): the font file, or %NULL
 */
const gchar *
lf_l10n_get_fallback_font(
	LfL10n *self,
	guint   font_index
);

/**
 * lf_l10n_get_serial:
 * @self: an #LfL10n
 *
 * Returns: a number that grows with every load, for caches
 */
guint
lf_l10n_get_serial(LfL10n *self);

/**
 * lf_l10n_get_builtin_csv:
 *
 * The built-in English table (`data/l10n/en.csv`, embedded): every
 * engine string the sources mark with LF_TR(), LF_TRN() or LF_N(), as
 * a `Key,Value` table translators copy to
 * `Text/Librefall_Strings.csv` (`librefall --generate-l10n-template`).
 *
 * Returns: (transfer none): the CSV text
 */
const gchar *
lf_l10n_get_builtin_csv(void);

/**
 * lf_l10n_is_builtin_key:
 * @english: a string
 *
 * Returns: %TRUE when @english is a key of the built-in table
 */
gboolean
lf_l10n_is_builtin_key(const gchar *english);

/**
 * lf_l10n_scan_source:
 * @source: C source text
 * @error: return location for a #GError, or %NULL
 *
 * Collects the strings @source marks for translation: the literal
 * arguments of LF_TR(), LF_N() and both literals of LF_TRN() (adjacent
 * literals concatenated, C escapes resolved).  Comments, other string
 * literals and preprocessor lines are skipped.  Each string becomes a
 * row { key, English text }: { s, s } for LF_TR() and LF_N(), and
 * { s#one, s } plus { s#other, p } for LF_TRN(s, p, n).  `make regen`
 * writes `data/l10n/en.csv` from the rows of every source
 * (tools/lf-l10n-scan); a test checks the table is current.
 *
 * Returns: (transfer full) (element-type GStrv) (nullable): the rows in
 *   source order, or %NULL with @error set when a marker's argument is
 *   not a string literal or a literal is malformed
 */
GPtrArray *
lf_l10n_scan_source(
	const gchar  *source,
	GError      **error
);

/**
 * lf_l10n_format_compatible:
 * @english: the English format string
 * @translated: a translation
 *
 * Returns: %TRUE when @translated has exactly @english's printf
 *   conversions in the same order (flags, widths and precisions may
 *   differ) and none of `%n`, `*` or positional arguments
 */
gboolean
lf_l10n_format_compatible(
	const gchar *english,
	const gchar *translated
);

/**
 * lf_tr:
 * @english: an English engine string
 *
 * lf_l10n_translate() on the default instance.
 *
 * Returns: (transfer none): the interned translation, or @english
 */
const gchar *
lf_tr(const gchar *english) G_GNUC_FORMAT(1);

/**
 * lf_tr_plural:
 * @singular: the English singular
 * @plural: the English plural
 * @n: the count
 *
 * lf_l10n_translate_plural() on the default instance.
 *
 * Returns: (transfer none): the interned text
 */
const gchar *
lf_tr_plural(
	const gchar *singular,
	const gchar *plural,
	gulong       n
) G_GNUC_FORMAT(1) G_GNUC_FORMAT(2);

G_END_DECLS

#endif /* LF_L10N_H */
