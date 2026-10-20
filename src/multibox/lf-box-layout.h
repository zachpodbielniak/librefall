/*
 * lf-box-layout.h - multibox layouts: named, resolution-aware
 *                   arrangements of a main window and the other boxes
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.3.  A layout says where the windows of a `librefall
 * --multibox N` launch go, ISBoxer style: slot 0 is the main character's
 * window, slots 1 .. N-1 the other boxes.  It is a YAML document (the
 * built-ins, and `multibox-layouts/<name>.yaml` in the configuration
 * directory) of regions given as fractions of an output's usable area:
 *
 *   name: tall-16x18
 *   match: { aspect: "16:18", outputs: 1 }
 *   gap: 4
 *   main:   { region: [0, 0.5, 1, 0.5], scale: 1.0, fps: 0 }
 *   others:
 *     - { region: [0, 0, 1, 0.5], cells: fit, columns: 3, rows: 3, scale: 0.5, fps: 30 }
 *
 * lf_box_layout_solve() turns a layout, the outputs and a box count into
 * pixel rectangles (#LfBoxSlot), and #LfBoxLayoutSet picks the layout
 * that fits an output best.  Nothing here touches a window: the box
 * controller (lf-box-controller.h) places them.  See
 * docs/control/multibox-layouts.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_BOX_LAYOUT_H
#define LF_BOX_LAYOUT_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_BOX_LAYOUT_DIRECTORY:
 * The directory of user layouts inside the configuration directory.
 */
#define LF_BOX_LAYOUT_DIRECTORY "multibox-layouts"

/**
 * LF_BOX_LAYOUT_MAX_REGIONS:
 * The most `others` regions one layout has.
 */
#define LF_BOX_LAYOUT_MAX_REGIONS (8)

/**
 * LF_BOX_LAYOUT_MAX_OUTPUTS:
 * The most outputs one layout spans.
 */
#define LF_BOX_LAYOUT_MAX_OUTPUTS (4)

/* ------------------------------------------------------------------ */
/* Value records                                                      */

/**
 * LfBoxRect:
 * @x: left edge, desktop (compositor layout) pixels
 * @y: top edge
 * @width: width in pixels
 * @height: height in pixels
 *
 * A rectangle on the desktop.
 */
typedef struct {
	gint x;
	gint y;
	gint width;
	gint height;
} LfBoxRect;

GType lf_box_rect_get_type(void) G_GNUC_CONST;
#define LF_TYPE_BOX_RECT (lf_box_rect_get_type())

/**
 * lf_box_rect_copy:
 * @rect: a rectangle
 *
 * Returns: (transfer full): a copy
 */
LfBoxRect *
lf_box_rect_copy(const LfBoxRect *rect);

/**
 * lf_box_rect_free:
 * @rect: (nullable): a rectangle from lf_box_rect_copy()
 */
void
lf_box_rect_free(LfBoxRect *rect);

/**
 * LfBoxOutput:
 * @name: the output's name ("DP-1"; "screen" without a compositor)
 * @area: its usable area (less bars) in desktop pixels
 * @focused: whether it holds the focus
 *
 * A monitor as the layouts see it.
 */
typedef struct {
	gchar     *name;
	LfBoxRect  area;
	gboolean   focused;
} LfBoxOutput;

GType lf_box_output_get_type(void) G_GNUC_CONST;
#define LF_TYPE_BOX_OUTPUT (lf_box_output_get_type())

/**
 * lf_box_output_new:
 * @name: the output's name
 * @x: the usable area's left edge
 * @y: its top edge
 * @width: its width (> 0)
 * @height: its height (> 0)
 *
 * Returns: (transfer full): a new output record, not focused
 */
LfBoxOutput *
lf_box_output_new(
	const gchar *name,
	gint         x,
	gint         y,
	gint         width,
	gint         height
);

/**
 * lf_box_output_copy:
 * @output: an output
 *
 * Returns: (transfer full): a copy
 */
LfBoxOutput *
lf_box_output_copy(const LfBoxOutput *output);

/**
 * lf_box_output_free:
 * @output: (nullable): an output
 */
void
lf_box_output_free(LfBoxOutput *output);

/**
 * LfBoxSlot:
 * @index: the slot, 0 for the main window
 * @output: the output it is on
 * @frame: the window's frame on the desktop (borders included)
 * @scale: the render scale the box draws its 3D view at (0.25 .. 1)
 * @fps: the frame rate cap of the box, 0 for none
 *
 * One solved slot of a layout.
 */
typedef struct {
	guint      index;
	gchar     *output;
	LfBoxRect  frame;
	gdouble    scale;
	gint       fps;
} LfBoxSlot;

GType lf_box_slot_get_type(void) G_GNUC_CONST;
#define LF_TYPE_BOX_SLOT (lf_box_slot_get_type())

/**
 * lf_box_slot_copy:
 * @slot: a slot
 *
 * Returns: (transfer full): a copy
 */
LfBoxSlot *
lf_box_slot_copy(const LfBoxSlot *slot);

/**
 * lf_box_slot_free:
 * @slot: (nullable): a slot
 */
void
lf_box_slot_free(LfBoxSlot *slot);

/* ------------------------------------------------------------------ */
/* LfBoxLayout                                                        */

#define LF_TYPE_BOX_LAYOUT (lf_box_layout_get_type())
G_DECLARE_FINAL_TYPE(LfBoxLayout, lf_box_layout, LF, BOX_LAYOUT, GObject)

/**
 * lf_box_layout_name_is_valid:
 * @name: (nullable): a candidate layout name
 *
 * Returns: %TRUE for 1 .. 48 ASCII letters, digits, `-`, `_` and `.`,
 *   starting with a letter or a digit
 */
gboolean
lf_box_layout_name_is_valid(const gchar *name);

/**
 * lf_box_layout_new_from_yaml:
 * @text: the YAML document
 * @length: its length, or -1 when NUL-terminated
 * @origin: (nullable): where it came from, for the messages (a file)
 * @error: return location for a #GError
 *
 * Parses and checks a layout: a valid name, regions inside 0 .. 1 that
 * fit their output, known keys only, sensible numbers.
 *
 * Returns: (transfer full) (nullable): the layout; %NULL with
 *   %LF_ERROR_INVALID_DATA naming @origin and the problem
 */
LfBoxLayout *
lf_box_layout_new_from_yaml(
	const gchar  *text,
	gssize        length,
	const gchar  *origin,
	GError      **error
);

/**
 * lf_box_layout_new_from_file:
 * @path: a YAML file
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the layout; %NULL with
 *   %LF_ERROR_IO when the file cannot be read, else the errors of
 *   lf_box_layout_new_from_yaml()
 */
LfBoxLayout *
lf_box_layout_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_box_layout_to_yaml:
 * @self: an #LfBoxLayout
 *
 * The layout as YAML that lf_box_layout_new_from_yaml() reads back to
 * an equal layout (lf_box_layout_equal()).
 *
 * Returns: (transfer full): the document
 */
gchar *
lf_box_layout_to_yaml(LfBoxLayout *self);

/**
 * lf_box_layout_equal:
 * @a: an #LfBoxLayout
 * @b: another
 *
 * Returns: %TRUE when both describe the same arrangement (the name, the
 *   description, the match, every number and region)
 */
gboolean
lf_box_layout_equal(
	LfBoxLayout *a,
	LfBoxLayout *b
);

/**
 * lf_box_layout_get_name:
 * @self: an #LfBoxLayout
 *
 * Returns: (transfer none): the name
 */
const gchar *
lf_box_layout_get_name(LfBoxLayout *self);

/**
 * lf_box_layout_get_description:
 * @self: an #LfBoxLayout
 *
 * Returns: (transfer none): what it is for ("" when it says nothing)
 */
const gchar *
lf_box_layout_get_description(LfBoxLayout *self);

/**
 * lf_box_layout_get_outputs_needed:
 * @self: an #LfBoxLayout
 *
 * Returns: the outputs it spans (1 for a single-monitor layout)
 */
guint
lf_box_layout_get_outputs_needed(LfBoxLayout *self);

/**
 * lf_box_layout_get_capacity:
 * @self: an #LfBoxLayout
 *
 * Returns: the most boxes it holds (the main one included), 0 for no
 *   limit
 */
guint
lf_box_layout_get_capacity(LfBoxLayout *self);

/**
 * lf_box_layout_get_builtin:
 * @self: an #LfBoxLayout
 *
 * Returns: whether it is one of librefall's own
 */
gboolean
lf_box_layout_get_builtin(LfBoxLayout *self);

/**
 * lf_box_layout_get_origin:
 * @self: an #LfBoxLayout
 *
 * Returns: (transfer none) (nullable): the file it came from, %NULL for
 *   a built-in or one made from text
 */
const gchar *
lf_box_layout_get_origin(LfBoxLayout *self);

/**
 * lf_box_layout_match:
 * @self: an #LfBoxLayout
 * @output: the output the main window goes on
 * @n_outputs: the outputs connected
 * @count: the boxes
 *
 * How well the layout suits @output (its resolution and aspect ratio):
 * -1 when it does not (another resolution or aspect, too many boxes, a
 * multi-monitor layout: those are chosen by name only), else a score,
 * higher being better: an exact resolution beats an aspect ratio, which
 * beats a range, which beats a layout for any output; the layout's
 * `priority` adds to it.
 *
 * Returns: the score, or -1
 */
gint
lf_box_layout_match(
	LfBoxLayout       *self,
	const LfBoxOutput *output,
	guint              n_outputs,
	guint              count
);

/**
 * lf_box_layout_solve:
 * @self: an #LfBoxLayout
 * @outputs: (element-type LfBoxOutput): the outputs in the layout's
 *   order: the main window's output first, then the others
 * @count: the boxes, 1 .. lf_box_layout_get_capacity() (or any when that
 *   is 0)
 * @error: return location for a #GError
 *
 * The slots of @count boxes: slot 0 the main window's region, slots
 * 1 .. @count - 1 the `others` regions filled in order (a region full at
 * its capacity passes on to the next).  A `fit` region splits itself
 * into as few rows as its column limit allows (`columns: 3` puts 9 boxes
 * in 3 rows, 4 in 2 rows of 2, 3 in one row), spreading the boxes evenly
 * over the rows; a `fixed` region has cells of one size, filled row by
 * row.  The layout's margin keeps windows off the outputs' edges and its
 * gap apart from each other.
 *
 * Returns: (transfer full) (element-type LfBoxSlot) (nullable): @count
 *   slots; %NULL with %LF_ERROR_INVALID_DATA when the layout needs more
 *   outputs than given, cannot hold @count boxes, or a window would be
 *   smaller than 16 pixels
 */
GPtrArray *
lf_box_layout_solve(
	LfBoxLayout  *self,
	GPtrArray    *outputs,
	guint         count,
	GError      **error
);

/* ------------------------------------------------------------------ */
/* LfBoxLayoutSet                                                     */

#define LF_TYPE_BOX_LAYOUT_SET (lf_box_layout_set_get_type())
G_DECLARE_FINAL_TYPE(LfBoxLayoutSet, lf_box_layout_set, LF, BOX_LAYOUT_SET, GObject)

/**
 * lf_box_layout_set_new:
 *
 * The built-in layouts: `tall-16x18` (the main window on the bottom
 * half, the others in 1 .. 3 rows on the top half), `wide-16x9`
 * (2560x1440, 1920x1080, 3840x2160: the main window large at the top
 * left, the others in a column and a row around it), `ultrawide-21x9`,
 * `superwide-32x9`, `dual-monitor` (the main window on one output, the
 * others in a grid on the next) and `fallback` (any output).
 *
 * Returns: (transfer full): a set of the built-ins
 */
LfBoxLayoutSet *
lf_box_layout_set_new(void);

/**
 * lf_box_layout_set_add:
 * @self: an #LfBoxLayoutSet
 * @layout: a layout; one of the same name is replaced
 */
void
lf_box_layout_set_add(
	LfBoxLayoutSet *self,
	LfBoxLayout    *layout
);

/**
 * lf_box_layout_set_load_directory:
 * @self: an #LfBoxLayoutSet
 * @directory: a directory of `*.yaml` layouts
 * @error: return location for a #GError
 *
 * Reads every `*.yaml` file of @directory (a missing directory has
 * none).  All of them are read and checked first: one bad file adds none
 * of them.
 *
 * Returns: the layouts added, or -1 with the error of the first bad file
 */
gint
lf_box_layout_set_load_directory(
	LfBoxLayoutSet  *self,
	const gchar     *directory,
	GError         **error
);

/**
 * lf_box_layout_set_lookup:
 * @self: an #LfBoxLayoutSet
 * @name: a layout name
 *
 * Returns: (transfer none) (nullable): the layout of that name
 */
LfBoxLayout *
lf_box_layout_set_lookup(
	LfBoxLayoutSet *self,
	const gchar    *name
);

/**
 * lf_box_layout_set_list_names:
 * @self: an #LfBoxLayoutSet
 *
 * Returns: (transfer full): every layout's name, sorted
 */
GStrv
lf_box_layout_set_list_names(LfBoxLayoutSet *self);

/**
 * lf_box_layout_set_select:
 * @self: an #LfBoxLayoutSet
 * @output: the output the main window goes on
 * @n_outputs: the outputs connected
 * @count: the boxes
 *
 * The best layout for @output by lf_box_layout_match(); between equal
 * scores a user layout wins over a built-in, then the earlier name.
 *
 * Returns: (transfer none) (nullable): the layout, %NULL when none
 *   matches (the set's `fallback` matches any output while it is there)
 */
LfBoxLayout *
lf_box_layout_set_select(
	LfBoxLayoutSet    *self,
	const LfBoxOutput *output,
	guint              n_outputs,
	guint              count
);

/**
 * lf_box_layout_builtin_source:
 * @name: a built-in layout's name
 *
 * Returns: (transfer none) (nullable): its YAML, a starting point for a
 *   layout of one's own
 */
const gchar *
lf_box_layout_builtin_source(const gchar *name);

G_END_DECLS

#endif /* LF_BOX_LAYOUT_H */
