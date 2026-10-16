/*
 * lf-ui-layout-private.h - declarative frame files (ui/NAME.yaml) for addons
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.
 *
 * An addon's frame files hold `templates:` (named, virtual frame specs
 * other specs inherit from) and `frames:` (specs instantiated when the
 * addon loads).  Parsing produces LfUiSpec trees; resolving one folds
 * its templates in (inheritance, recursively, with cycle detection);
 * instantiating one creates the frames through lf_ui_manager_create_frame()
 * and binds its scripts through a caller-supplied binder (the addon
 * host binds them to the addon's scripting context).  The file format
 * is documented in docs/ui/addons.org.
 */

#ifndef LF_UI_LAYOUT_PRIVATE_H
#define LF_UI_LAYOUT_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* deepest template chain before resolution gives up (cycles end here) */
#define LF_UI_SPEC_MAX_DEPTH (16)

typedef struct _LfUiSpec LfUiSpec;

/* frees a spec and its children; NULL is ignored */
G_GNUC_INTERNAL void
lf_ui_spec_free(LfUiSpec *spec);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfUiSpec, lf_ui_spec_free)

/*
 * a spec for WoW's CreateFrame(): @type_name (NULL: from the templates),
 * @name and the comma-separated template names in @inherits (nullable)
 */
G_GNUC_INTERNAL LfUiSpec *
lf_ui_spec_new_simple(
	const gchar *type_name,
	const gchar *name,
	const gchar *inherits
);

/* the global name the spec asks for, or NULL */
G_GNUC_INTERNAL const gchar *
lf_ui_spec_get_name(const LfUiSpec *spec);

/* the widget type ("Frame" when neither the spec nor a template sets one) */
G_GNUC_INTERNAL const gchar *
lf_ui_spec_get_type_name(const LfUiSpec *spec);

/*
 * lf_ui_layout_parse:
 * Parses one frame file.  Every template is inserted into @templates
 * (name -> LfUiSpec, the table owns the values) and every top-level
 * frame appended to @frames (a GPtrArray freeing with lf_ui_spec_free).
 * Unknown keys, bad values and duplicate template names (within the
 * table) fail with LF_ERROR_INVALID_DATA naming @origin; on failure
 * neither container is changed.
 */
G_GNUC_INTERNAL gboolean
lf_ui_layout_parse(
	const gchar  *text,
	gssize        length,
	const gchar  *origin,
	GHashTable   *templates,
	GPtrArray    *frames,
	GError      **error
);

/* finds a template by name for resolution; NULL when unknown */
typedef const LfUiSpec *(*LfUiTemplateLookup)(const gchar *name,
                                              gpointer     user_data);

/*
 * lf_ui_spec_resolve:
 * A new spec with every inherited template folded in, in `inherits`
 * order, then the spec's own fields (own fields win; anchors are
 * replaced as a whole; events add up; children of templates come
 * before the spec's own).  Children are resolved too.  An unknown
 * template or a chain deeper than LF_UI_SPEC_MAX_DEPTH (a cycle) fails
 * with LF_ERROR_INVALID_DATA.
 */
G_GNUC_INTERNAL LfUiSpec *
lf_ui_spec_resolve(
	const LfUiSpec      *spec,
	LfUiTemplateLookup   lookup,
	gpointer             user_data,
	GError             **error
);

/* binds the script function @function to @slot of @frame */
typedef gboolean (*LfUiScriptBinder)(LfUiFrame    *frame,
                                     LfUiScript    slot,
                                     const gchar  *function,
                                     gpointer      user_data,
                                     GError      **error);

/*
 * lf_ui_spec_instantiate:
 * Creates the frame tree of a resolved spec under @parent (NULL: the
 * spec's `parent:` name, else UIParent) owned by @owner.  @name, when
 * set, replaces the spec's name.  "$parent" in names and relative-to
 * values expands to the parent frame's name.  Scripts are bound with
 * @binder (a spec with scripts and no binder fails); once the whole
 * tree exists, OnLoad runs children first.  On failure every frame
 * created so far is destroyed.
 */
G_GNUC_INTERNAL LfUiFrame *
lf_ui_spec_instantiate(
	const LfUiSpec    *spec,
	LfUiManager       *ui,
	LfUiFrame         *parent,
	const gchar       *name,
	const gchar       *owner,
	LfUiScriptBinder   binder,
	gpointer           binder_data,
	GError           **error
);

G_END_DECLS

#endif /* LF_UI_LAYOUT_PRIVATE_H */
