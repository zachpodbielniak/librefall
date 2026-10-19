/*
 * lf-vr-keyboard.c - the virtual keyboard of the headset
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Gaps (G10); see lf-vr-keyboard.h.  The layout is five rows on a
 * 1000 x 340 canvas, each key a cell of 1 unit wide (digit and letter
 * rows) or more (shift, backspace, enter, the space bar); rows are
 * centred.  Pressing a key never depends on the drawing: the keys are the
 * data and lf_vr_keyboard_key_at() the only hit test.
 */

#include "librefall.h"

#include <string.h>

/* one key: its label, the text sent, the shifted text and its width in units */
typedef struct {
	const gchar *label;
	const gchar *text;      /* a character, or a UI key name when special */
	const gchar *shifted;   /* the text with shift (NULL: the same) */
	gfloat       units;
	gboolean     special;   /* text is a UI key name; shift is the key "Shift" */
	gfloat       x;
	gfloat       y;
	gfloat       width;
	gfloat       height;
} Key;

struct _LfVrKeyboard {
	GObject   parent_instance;

	GArray   *keys;        /* Key */
	gboolean  shift;
	gchar     sent[16];
};

G_DEFINE_FINAL_TYPE(LfVrKeyboard, lf_vr_keyboard, G_TYPE_OBJECT)

/* the rows; a NULL label ends a row, a NULL row ends the layout */
#define K(l, t, s) { l, t, s, 1.0f, FALSE, 0, 0, 0, 0 }
#define SP(l, t, u) { l, t, NULL, u, TRUE, 0, 0, 0, 0 }
static const Key row_digits[] = {
	K("1", "1", "!"), K("2", "2", "@"), K("3", "3", "#"), K("4", "4", "$"), K("5", "5", "%"),
	K("6", "6", "^"), K("7", "7", "&"), K("8", "8", "*"), K("9", "9", "("), K("0", "0", ")"),
	K("-", "-", "_"), SP("Back", "Backspace", 2.0f), { NULL, NULL, NULL, 0, FALSE, 0, 0, 0, 0 }
};
static const Key row_top[] = {
	K("q", "q", "Q"), K("w", "w", "W"), K("e", "e", "E"), K("r", "r", "R"), K("t", "t", "T"),
	K("y", "y", "Y"), K("u", "u", "U"), K("i", "i", "I"), K("o", "o", "O"), K("p", "p", "P"),
	{ NULL, NULL, NULL, 0, FALSE, 0, 0, 0, 0 }
};
static const Key row_home[] = {
	K("a", "a", "A"), K("s", "s", "S"), K("d", "d", "D"), K("f", "f", "F"), K("g", "g", "G"),
	K("h", "h", "H"), K("j", "j", "J"), K("k", "k", "K"), K("l", "l", "L"), K("'", "'", "\""),
	{ NULL, NULL, NULL, 0, FALSE, 0, 0, 0, 0 }
};
static const Key row_bottom[] = {
	SP("Shift", "Shift", 2.0f), K("z", "z", "Z"), K("x", "x", "X"), K("c", "c", "C"), K("v", "v", "V"),
	K("b", "b", "B"), K("n", "n", "N"), K("m", "m", "M"), K(",", ",", ";"), K(".", ".", ":"),
	{ NULL, NULL, NULL, 0, FALSE, 0, 0, 0, 0 }
};
static const Key row_space[] = {
	SP("Esc", "Escape", 2.0f), SP("Space", " ", 6.0f), SP("Enter", "Enter", 2.0f),
	{ NULL, NULL, NULL, 0, FALSE, 0, 0, 0, 0 }
};
#undef K
#undef SP

static const Key *const rows[] = { row_digits, row_top, row_home, row_bottom, row_space };

static void
lf_vr_keyboard_finalize(GObject *object)
{
	g_array_unref(LF_VR_KEYBOARD(object)->keys);
	G_OBJECT_CLASS(lf_vr_keyboard_parent_class)->finalize(object);
}

static void
lf_vr_keyboard_class_init(LfVrKeyboardClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_vr_keyboard_finalize;
}

static void
lf_vr_keyboard_init(LfVrKeyboard *self)
{
	gfloat unit;
	gfloat row_height;
	guint r;
	guint i;

	self->keys = g_array_new(FALSE, FALSE, sizeof(Key));

	/* the widest row is 13 units: the digits row (11 keys and a double back key) */
	unit = (gfloat)LF_VR_KEYBOARD_WIDTH / 13.2f;
	row_height = (gfloat)LF_VR_KEYBOARD_HEIGHT / (gfloat)G_N_ELEMENTS(rows);
	for (r = 0; r < G_N_ELEMENTS(rows); r++) {
		gfloat total;
		gfloat x;

		total = 0.0f;
		for (i = 0; rows[r][i].label != NULL; i++)
			total += rows[r][i].units;
		x = ((gfloat)LF_VR_KEYBOARD_WIDTH - total * unit) * 0.5f;
		for (i = 0; rows[r][i].label != NULL; i++) {
			Key key;

			key = rows[r][i];
			key.x = x;
			key.y = (gfloat)r * row_height;
			key.width = key.units * unit;
			key.height = row_height;
			g_array_append_val(self->keys, key);
			x += key.width;
		}
	}
}

LfVrKeyboard *
lf_vr_keyboard_new(void)
{
	return (LfVrKeyboard *)g_object_new(LF_TYPE_VR_KEYBOARD, NULL);
}

guint
lf_vr_keyboard_get_key_count(LfVrKeyboard *self)
{
	g_return_val_if_fail(LF_IS_VR_KEYBOARD(self), 0);

	return self->keys->len;
}

const gchar *
lf_vr_keyboard_get_key(
	LfVrKeyboard *self,
	guint         index,
	gfloat       *x,
	gfloat       *y,
	gfloat       *width,
	gfloat       *height
){
	const Key *key;

	g_return_val_if_fail(LF_IS_VR_KEYBOARD(self), NULL);

	if (index >= self->keys->len)
		return NULL;
	key = &g_array_index(self->keys, Key, index);
	if (x != NULL)
		*x = key->x;
	if (y != NULL)
		*y = key->y;
	if (width != NULL)
		*width = key->width;
	if (height != NULL)
		*height = key->height;
	/* letters read as capitals while shift is down */
	if (self->shift && !key->special && key->shifted != NULL)
		return key->shifted;
	return key->label;
}

gint
lf_vr_keyboard_key_at(
	LfVrKeyboard *self,
	gfloat        x,
	gfloat        y
){
	guint i;

	g_return_val_if_fail(LF_IS_VR_KEYBOARD(self), -1);

	for (i = 0; i < self->keys->len; i++) {
		const Key *key = &g_array_index(self->keys, Key, i);

		if (x >= key->x && x < key->x + key->width && y >= key->y && y < key->y + key->height)
			return (gint)i;
	}
	return -1;
}

const gchar *
lf_vr_keyboard_press(
	LfVrKeyboard *self,
	guint         index
){
	const Key *key;
	const gchar *text;

	g_return_val_if_fail(LF_IS_VR_KEYBOARD(self), NULL);

	if (index >= self->keys->len)
		return NULL;
	key = &g_array_index(self->keys, Key, index);
	if (key->special && g_strcmp0(key->text, "Shift") == 0) {
		self->shift = !self->shift;
		return NULL;
	}
	text = (self->shift && !key->special && key->shifted != NULL) ? key->shifted : key->text;
	g_strlcpy(self->sent, text, sizeof(self->sent));
	self->shift = FALSE;
	return self->sent;
}

gboolean
lf_vr_keyboard_get_shift(LfVrKeyboard *self)
{
	g_return_val_if_fail(LF_IS_VR_KEYBOARD(self), FALSE);

	return self->shift;
}
