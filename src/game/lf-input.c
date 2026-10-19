/*
 * lf-input.c - named input actions bound from the configuration
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

typedef struct {
	const gchar *name;
	gint         code;
} KeyName;

/* named keys; letters, digits, F1-F12 and KP0-KP9 are parsed */
static const KeyName key_names[] = {
	{ "Space", GRL_KEY_SPACE },
	{ "Escape", GRL_KEY_ESCAPE },
	{ "Enter", GRL_KEY_ENTER },
	{ "Return", GRL_KEY_ENTER },
	{ "Tab", GRL_KEY_TAB },
	{ "Backspace", GRL_KEY_BACKSPACE },
	{ "Insert", GRL_KEY_INSERT },
	{ "Delete", GRL_KEY_DELETE },
	{ "Right", GRL_KEY_RIGHT },
	{ "Left", GRL_KEY_LEFT },
	{ "Down", GRL_KEY_DOWN },
	{ "Up", GRL_KEY_UP },
	{ "PageUp", GRL_KEY_PAGE_UP },
	{ "PageDown", GRL_KEY_PAGE_DOWN },
	{ "Home", GRL_KEY_HOME },
	{ "End", GRL_KEY_END },
	{ "CapsLock", GRL_KEY_CAPS_LOCK },
	{ "Pause", GRL_KEY_PAUSE },
	{ "LeftShift", GRL_KEY_LEFT_SHIFT },
	{ "RightShift", GRL_KEY_RIGHT_SHIFT },
	{ "LeftControl", GRL_KEY_LEFT_CONTROL },
	{ "RightControl", GRL_KEY_RIGHT_CONTROL },
	{ "LeftAlt", GRL_KEY_LEFT_ALT },
	{ "RightAlt", GRL_KEY_RIGHT_ALT },
	{ "Apostrophe", GRL_KEY_APOSTROPHE },
	{ "Comma", GRL_KEY_COMMA },
	{ "Minus", GRL_KEY_MINUS },
	{ "Period", GRL_KEY_PERIOD },
	{ "Slash", GRL_KEY_SLASH },
	{ "Semicolon", GRL_KEY_SEMICOLON },
	{ "Equal", GRL_KEY_EQUAL },
	{ "LeftBracket", GRL_KEY_LEFT_BRACKET },
	{ "Backslash", GRL_KEY_BACKSLASH },
	{ "RightBracket", GRL_KEY_RIGHT_BRACKET },
	{ "Grave", GRL_KEY_GRAVE },
	{ "KPEnter", GRL_KEY_KP_ENTER },
	{ "KPAdd", GRL_KEY_KP_ADD },
	{ "KPSubtract", GRL_KEY_KP_SUBTRACT }
};

/* M7 parity (U7.3): the first gamepad (Daggerfall Unity's joystick
 * bindings, read through graylib); stick directions are AXIS_BASE +
 * axis * 2 + (1 positive) */
#define PAD_AXIS(axis, positive) (LF_INPUT_GAMEPAD_AXIS_BASE + (gint)(axis) * 2 + ((positive) ? 1 : 0))

static const KeyName pad_names[] = {
	{ "PadUp", GRL_GAMEPAD_BUTTON_LEFT_FACE_UP },
	{ "PadRight", GRL_GAMEPAD_BUTTON_LEFT_FACE_RIGHT },
	{ "PadDown", GRL_GAMEPAD_BUTTON_LEFT_FACE_DOWN },
	{ "PadLeft", GRL_GAMEPAD_BUTTON_LEFT_FACE_LEFT },
	{ "PadY", GRL_GAMEPAD_BUTTON_RIGHT_FACE_UP },
	{ "PadB", GRL_GAMEPAD_BUTTON_RIGHT_FACE_RIGHT },
	{ "PadA", GRL_GAMEPAD_BUTTON_RIGHT_FACE_DOWN },
	{ "PadX", GRL_GAMEPAD_BUTTON_RIGHT_FACE_LEFT },
	{ "PadLB", GRL_GAMEPAD_BUTTON_LEFT_TRIGGER_1 },
	{ "PadLT", GRL_GAMEPAD_BUTTON_LEFT_TRIGGER_2 },
	{ "PadRB", GRL_GAMEPAD_BUTTON_RIGHT_TRIGGER_1 },
	{ "PadRT", GRL_GAMEPAD_BUTTON_RIGHT_TRIGGER_2 },
	{ "PadBack", GRL_GAMEPAD_BUTTON_MIDDLE_LEFT },
	{ "PadGuide", GRL_GAMEPAD_BUTTON_MIDDLE },
	{ "PadStart", GRL_GAMEPAD_BUTTON_MIDDLE_RIGHT },
	{ "PadLeftStick", GRL_GAMEPAD_BUTTON_LEFT_THUMB },
	{ "PadRightStick", GRL_GAMEPAD_BUTTON_RIGHT_THUMB },
	{ "PadLeftStickLeft", PAD_AXIS(GRL_GAMEPAD_AXIS_LEFT_X, FALSE) },
	{ "PadLeftStickRight", PAD_AXIS(GRL_GAMEPAD_AXIS_LEFT_X, TRUE) },
	{ "PadLeftStickUp", PAD_AXIS(GRL_GAMEPAD_AXIS_LEFT_Y, FALSE) },
	{ "PadLeftStickDown", PAD_AXIS(GRL_GAMEPAD_AXIS_LEFT_Y, TRUE) },
	{ "PadRightStickLeft", PAD_AXIS(GRL_GAMEPAD_AXIS_RIGHT_X, FALSE) },
	{ "PadRightStickRight", PAD_AXIS(GRL_GAMEPAD_AXIS_RIGHT_X, TRUE) },
	{ "PadRightStickUp", PAD_AXIS(GRL_GAMEPAD_AXIS_RIGHT_Y, FALSE) },
	{ "PadRightStickDown", PAD_AXIS(GRL_GAMEPAD_AXIS_RIGHT_Y, TRUE) }
};

static const KeyName mouse_names[] = {
	{ "MouseLeft", GRL_MOUSE_BUTTON_LEFT },
	{ "MouseRight", GRL_MOUSE_BUTTON_RIGHT },
	{ "MouseMiddle", GRL_MOUSE_BUTTON_MIDDLE },
	{ "MouseSide", GRL_MOUSE_BUTTON_SIDE },
	{ "MouseExtra", GRL_MOUSE_BUTTON_EXTRA }
};

gboolean
lf_input_parse_key(
	const gchar   *name,
	LfInputDevice *device,
	gint          *code
){
	guint64 number;
	guint i;

	g_return_val_if_fail(device != NULL && code != NULL, FALSE);

	if (name == NULL || name[0] == '\0')
		return FALSE;

	*device = LF_INPUT_DEVICE_KEY;

	/* single letter or digit: raylib codes are their ASCII values */
	if (name[1] == '\0') {
		if (g_ascii_isalpha(name[0])) {
			*code = g_ascii_toupper(name[0]);
			return TRUE;
		}
		if (g_ascii_isdigit(name[0])) {
			*code = name[0];
			return TRUE;
		}
	}

	/* F1..F12 */
	if ((name[0] == 'F' || name[0] == 'f') &&
	    g_ascii_string_to_unsigned(name + 1, 10, 1, 12, &number, NULL)) {
		*code = GRL_KEY_F1 + (gint)number - 1;
		return TRUE;
	}

	/* KP0..KP9 */
	if (g_ascii_strncasecmp(name, "KP", 2) == 0 &&
	    g_ascii_string_to_unsigned(name + 2, 10, 0, 9, &number, NULL)) {
		*code = GRL_KEY_KP_0 + (gint)number;
		return TRUE;
	}

	for (i = 0; i < G_N_ELEMENTS(key_names); i++) {
		if (g_ascii_strcasecmp(name, key_names[i].name) == 0) {
			*code = key_names[i].code;
			return TRUE;
		}
	}

	for (i = 0; i < G_N_ELEMENTS(mouse_names); i++) {
		if (g_ascii_strcasecmp(name, mouse_names[i].name) == 0) {
			*device = LF_INPUT_DEVICE_MOUSE;
			*code = mouse_names[i].code;
			return TRUE;
		}
	}

	for (i = 0; i < G_N_ELEMENTS(pad_names); i++) {
		if (g_ascii_strcasecmp(name, pad_names[i].name) == 0) {
			*device = LF_INPUT_DEVICE_GAMEPAD;
			*code = pad_names[i].code;
			return TRUE;
		}
	}
	return FALSE;
}

/* G7: the keys a keyboard chord may hold (modifiers: they type nothing) */
static gboolean
is_chord_modifier_key(gint code)
{
	return code == GRL_KEY_LEFT_SHIFT || code == GRL_KEY_RIGHT_SHIFT || code == GRL_KEY_LEFT_CONTROL ||
	       code == GRL_KEY_RIGHT_CONTROL || code == GRL_KEY_LEFT_ALT || code == GRL_KEY_RIGHT_ALT ||
	       code == GRL_KEY_LEFT_SUPER || code == GRL_KEY_RIGHT_SUPER;
}

/*
 * lf_input_parse_binding:
 * A chord is two gamepad button names joined by "+": the first is the
 * modifier held, the second the button pressed.  G7: or a modifier key
 * (Shift, Control, Alt, Super) and a key ("RightShift+1").  Anything else
 * is one key as lf_input_parse_key() reads it.
 */
gboolean
lf_input_parse_binding(
	const gchar   *name,
	LfInputDevice *device,
	gint          *code,
	gint          *mod_code
){
	g_autofree gchar *first = NULL;
	LfInputDevice mod_device;
	const gchar *plus;
	gint modifier;

	g_return_val_if_fail(device != NULL && code != NULL, FALSE);

	if (mod_code != NULL)
		*mod_code = -1;
	if (name == NULL)
		return FALSE;
	plus = strchr(name, '+');
	if (plus == NULL)
		return lf_input_parse_key(name, device, code);

	/* the modifier is a gamepad button and the main input another one, or
	 * (G7) a modifier key and a key */
	first = g_strndup(name, (gsize)(plus - name));
	if (!lf_input_parse_key(first, &mod_device, &modifier))
		return FALSE;
	if (mod_device == LF_INPUT_DEVICE_KEY) {
		if (!is_chord_modifier_key(modifier) || !lf_input_parse_key(plus + 1, device, code) ||
		    *device != LF_INPUT_DEVICE_KEY || *code == modifier)
			return FALSE;
		if (mod_code != NULL)
			*mod_code = modifier;
		return TRUE;
	}
	if (mod_device != LF_INPUT_DEVICE_GAMEPAD || modifier >= LF_INPUT_GAMEPAD_AXIS_BASE)
		return FALSE;
	if (!lf_input_parse_key(plus + 1, device, code) || *device != LF_INPUT_DEVICE_GAMEPAD ||
	    *code == modifier)
		return FALSE;
	if (mod_code != NULL)
		*mod_code = modifier;
	return TRUE;
}

/* lf_input_key_name: letters, digits, F and keypad keys, then the table */
gchar *
lf_input_key_name(gint code)
{
	guint i;

	if ((code >= 'A' && code <= 'Z') || (code >= '0' && code <= '9'))
		return g_strdup_printf("%c", (gchar)code);
	if (code >= GRL_KEY_F1 && code <= GRL_KEY_F12)
		return g_strdup_printf("F%d", code - GRL_KEY_F1 + 1);
	if (code >= GRL_KEY_KP_0 && code <= GRL_KEY_KP_9)
		return g_strdup_printf("KP%d", code - GRL_KEY_KP_0);
	for (i = 0; i < G_N_ELEMENTS(key_names); i++) {
		if (key_names[i].code == code)
			return g_strdup(key_names[i].name);
	}
	return NULL;
}

typedef struct {
	LfInputDevice device;
	gint          code;
	/* M21 (U21.1): a chord ("PadLB+PadA"): the gamepad button held with
	 * it, -1 for a plain binding; G7: or the modifier key of a keyboard
	 * chord ("RightShift+1"), on the binding's own device */
	gint          mod_code;
} Binding;

typedef struct {
	gchar    *name;
	GArray   *bindings;   /* Binding */
	gboolean  down;
	gboolean  pressed;    /* went down this frame and not consumed */
} Action;

/* an input held by lf_input_inject() for a number of polls */
typedef struct {
	LfInputDevice device;
	gint          code;
	guint         polls;
} Injected;

/* raw key codes watched (raylib's range) and mouse buttons */
#define LF_INPUT_RAW_CODES (349)
#define LF_INPUT_RAW_MOUSE (7)

struct _LfInput {
	GObject         parent_instance;

	GArray         *injected;  /* Injected (M7) */

	LfHookBus      *hooks;
	GPtrArray      *actions;   /* Action* */
	LfInputReader   reader;
	gpointer        reader_data;
	GDestroyNotify  reader_destroy;

	/* M7 parity: controls.enable-controller, controls.joystick-deadzone */
	gboolean        gamepad_enabled;
	gfloat          deadzone;

	/* M7 acceptance: the sticks as of the last poll, and injected leans
	 * (lf_input_inject_stick(); polls 0 = none) */
	gfloat          sticks[LF_INPUT_STICK_AXES];
	gfloat          stick_injected[LF_INPUT_STICK_AXES];
	guint           stick_polls[LF_INPUT_STICK_AXES];

	/* M8 (U8.3): presses made by action bars and macros (action names,
	 * pressed on the next poll without a key), and the device of the
	 * last press for the key labels' gamepad glyphs */
	GPtrArray      *triggered;
	LfInputDevice   last_device;
	/* the gaps unit: actions another program holds down (a multibox
	 * leader's held keys), read as if their key were down */
	GHashTable     *held;

	/* M21 (U21.1): while a window is open the pad's buttons navigate it:
	 * pad bindings of every action but the "ui-" ones read as up */
	gboolean        pad_ui_mode;

	/* G7: raw keys and mouse buttons, bound or not, for "any key stops
	 * the macros": which were down at the last poll, and whether one
	 * (a modifier aside) went down in it */
	guint8          raw_down[LF_INPUT_RAW_CODES];
	guint8          raw_mouse_down[LF_INPUT_RAW_MOUSE];
	gboolean        raw_pressed;
};

G_DEFINE_FINAL_TYPE(LfInput, lf_input, G_TYPE_OBJECT)

static void
action_free(gpointer data)
{
	Action *a;

	a = (Action *)data;
	g_free(a->name);
	g_array_unref(a->bindings);
	g_free(a);
}

/*
 * real_reader:
 * The keyboard, the mouse and (M7 parity) the first gamepad; its
 * user data is the LfInput, for the stick's dead zone.
 */
static gboolean
real_reader(
	LfInputDevice device,
	gint          code,
	gpointer      user_data
){
	LfInput *self;

	self = (LfInput *)user_data;
	if (device == LF_INPUT_DEVICE_MOUSE)
		return grl_input_is_mouse_button_down((GrlMouseButton)code);
	if (device == LF_INPUT_DEVICE_GAMEPAD) {
		gfloat value;
		gint axis;

		if (!grl_input_is_gamepad_available(0))
			return FALSE;
		if (code < LF_INPUT_GAMEPAD_AXIS_BASE)
			return grl_input_is_gamepad_button_down(0, (GrlGamepadButton)code);
		axis = (code - LF_INPUT_GAMEPAD_AXIS_BASE) / 2;
		value = grl_input_get_gamepad_axis_movement(0, (GrlGamepadAxis)axis);
		if ((code - LF_INPUT_GAMEPAD_AXIS_BASE) % 2 == 1)
			return value > (self != NULL ? self->deadzone : 0.25f);
		return value < -(self != NULL ? self->deadzone : 0.25f);
	}
	return grl_input_is_key_down((GrlKey)code);
}

static void
lf_input_dispose(GObject *object)
{
	LfInput *self;

	self = LF_INPUT(object);
	g_clear_object(&self->hooks);
	lf_input_set_reader(self, NULL, NULL, NULL);

	G_OBJECT_CLASS(lf_input_parent_class)->dispose(object);
}

static void
lf_input_finalize(GObject *object)
{
	g_array_unref(LF_INPUT(object)->injected);
	g_ptr_array_unref(LF_INPUT(object)->actions);
	g_ptr_array_unref(LF_INPUT(object)->triggered);
	g_hash_table_unref(LF_INPUT(object)->held);
	G_OBJECT_CLASS(lf_input_parent_class)->finalize(object);
}

static void
lf_input_class_init(LfInputClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_input_dispose;
	object_class->finalize = lf_input_finalize;
}

static void
lf_input_init(LfInput *self)
{
	self->actions = g_ptr_array_new_with_free_func(action_free);
	self->injected = g_array_new(FALSE, TRUE, sizeof(Injected));
	self->triggered = g_ptr_array_new_with_free_func(g_free);
	self->held = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->last_device = LF_INPUT_DEVICE_KEY;
	self->reader = real_reader;
	self->reader_data = self;
	self->gamepad_enabled = TRUE;
	self->deadzone = 0.25f;
}

/*
 * resolve_bindings:
 * Parses the keys @config binds to @action into @out (cleared first).
 * Unknown key names are warned about and skipped.
 */
static void
resolve_bindings(
	LfConfig    *config,
	const gchar *action,
	GArray      *out
){
	const gchar * const *keys;
	guint k;

	g_array_set_size(out, 0);
	keys = lf_config_get_binding(config, action);
	for (k = 0; keys != NULL && keys[k] != NULL; k++) {
		Binding binding;

		if (!lf_input_parse_binding(keys[k], &binding.device, &binding.code, &binding.mod_code)) {
			g_warning("input: unknown key '%s' for action '%s' ignored",
			          keys[k], action);
			continue;
		}
		g_array_append_val(out, binding);
	}
}

LfInput *
lf_input_new(
	LfConfig  *config,
	LfHookBus *hooks
){
	LfInput *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(hooks == NULL || LF_IS_HOOK_BUS(hooks), NULL);

	self = (LfInput *)g_object_new(LF_TYPE_INPUT, NULL);
	self->hooks = hooks != NULL ? (LfHookBus *)g_object_ref(hooks) : NULL;
	lf_input_reload_bindings(self, config);
	return self;
}

/*
 * lf_input_reload_bindings:
 * Every action of @config is resolved again; an action already known
 * keeps its held/pressed state (a rebind in the options window does not
 * fire a press), a new one is appended.  Actions @config no longer lists
 * keep no keys.
 */
void
lf_input_reload_bindings(
	LfInput  *self,
	LfConfig *config
){
	g_auto(GStrv) names = NULL;
	guint i;

	g_return_if_fail(LF_IS_INPUT(self));
	g_return_if_fail(LF_IS_CONFIG(config));

	/* M7 parity: the gamepad's switch and dead zone */
	{
		gboolean enabled;
		gdouble deadzone;

		g_object_get(config, "controls-enable-controller", &enabled,
		             "controls-joystick-deadzone", &deadzone, NULL);
		self->gamepad_enabled = enabled;
		self->deadzone = (gfloat)CLAMP(deadzone, 0.0, 0.9);
	}

	/* actions the configuration dropped lose their keys */
	for (i = 0; i < self->actions->len; i++) {
		Action *known;

		known = (Action *)g_ptr_array_index(self->actions, i);
		if (lf_config_get_binding(config, known->name) == NULL)
			g_array_set_size(known->bindings, 0);
	}

	names = lf_config_list_actions(config);
	for (i = 0; names[i] != NULL; i++) {
		Action *action;
		guint j;

		action = NULL;
		for (j = 0; j < self->actions->len; j++) {
			Action *known;

			known = (Action *)g_ptr_array_index(self->actions, j);
			if (strcmp(known->name, names[i]) == 0) {
				action = known;
				break;
			}
		}
		if (action == NULL) {
			action = g_new0(Action, 1);
			action->name = g_strdup(names[i]);
			action->bindings = g_array_new(FALSE, FALSE, sizeof(Binding));
			g_ptr_array_add(self->actions, action);
		}
		resolve_bindings(config, names[i], action->bindings);
	}
}

void
lf_input_set_reader(
	LfInput        *self,
	LfInputReader   reader,
	gpointer        user_data,
	GDestroyNotify  destroy
){
	g_return_if_fail(LF_IS_INPUT(self));

	if (self->reader_destroy != NULL)
		self->reader_destroy(self->reader_data);

	self->reader = reader != NULL ? reader : real_reader;
	self->reader_data = reader != NULL ? user_data : self;
	self->reader_destroy = reader != NULL ? destroy : NULL;
	/* the real reader keeps no caller data */
	if (reader == NULL && destroy != NULL)
		destroy(user_data);
}

static Action *
find_action(
	LfInput     *self,
	const gchar *name
){
	guint i;

	for (i = 0; i < self->actions->len; i++) {
		Action *a;

		a = (Action *)g_ptr_array_index(self->actions, i);
		if (g_strcmp0(a->name, name) == 0)
			return a;
	}
	return NULL;
}

void
lf_input_inject(
	LfInput       *self,
	LfInputDevice  device,
	gint           code,
	guint          polls
){
	Injected entry;
	guint i;

	g_return_if_fail(LF_IS_INPUT(self));

	polls = MAX(polls, 1u);
	for (i = 0; i < self->injected->len; i++) {
		Injected *held;

		held = &g_array_index(self->injected, Injected, i);
		if (held->device == device && held->code == code) {
			held->polls = MAX(held->polls, polls);
			return;
		}
	}
	entry.device = device;
	entry.code = code;
	entry.polls = polls;
	g_array_append_val(self->injected, entry);
}

gboolean
lf_input_inject_key(
	LfInput     *self,
	const gchar *name,
	guint        polls
){
	LfInputDevice device;
	gint code;

	g_return_val_if_fail(LF_IS_INPUT(self), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);

	if (!lf_input_parse_key(name, &device, &code))
		return FALSE;
	lf_input_inject(self, device, code, polls);
	return TRUE;
}

guint
lf_input_get_injected_count(LfInput *self)
{
	g_return_val_if_fail(LF_IS_INPUT(self), 0);

	return self->injected->len;
}

/* whether an injected input holds @binding down this poll */
static gboolean
injected_down(
	LfInput       *self,
	LfInputDevice  device,
	gint           code
){
	guint i;

	for (i = 0; i < self->injected->len; i++) {
		Injected *held;

		held = &g_array_index(self->injected, Injected, i);
		if (held->device == device && held->code == code)
			return TRUE;
	}
	return FALSE;
}

/* whether a physical input is held this poll (the reader or an injection) */
static gboolean
input_held(
	LfInput       *self,
	LfInputDevice  device,
	gint           code
){
	if (device == LF_INPUT_DEVICE_GAMEPAD && !self->gamepad_enabled)
		return FALSE;
	return self->reader(device, code, self->reader_data) || injected_down(self, device, code);
}

/*
 * binding_down:
 * Whether @binding is held.  A chord needs its modifier and its button;
 * a plain gamepad button that an active chord holds (LB held with A
 * makes "PadLB+PadA", not A) reads as up, so the chord never also fires
 * the plain action.  In the pad's window mode every gamepad binding but
 * the "ui-" actions' reads as up (the buttons navigate the window).
 */
static gboolean
binding_down(
	LfInput       *self,
	Action        *action,
	Binding       *binding,
	const Binding *claimed,
	guint          n_claimed
){
	guint c;

	if (binding->device == LF_INPUT_DEVICE_GAMEPAD) {
		if (!self->gamepad_enabled)
			return FALSE;
		if (self->pad_ui_mode && !g_str_has_prefix(action->name, "ui-"))
			return FALSE;
	}
	if (binding->mod_code >= 0) {
		return input_held(self, binding->device, binding->mod_code) &&
		       input_held(self, binding->device, binding->code);
	}
	/* a plain button or key that an active chord holds reads as up */
	for (c = 0; c < n_claimed; c++)
		if (claimed[c].device == binding->device && claimed[c].code == binding->code)
			return FALSE;
	return input_held(self, binding->device, binding->code);
}

/* whether some action binds the key or button (alone or as a chord's part) */
static gboolean
raw_is_bound(
	LfInput       *self,
	LfInputDevice  device,
	gint           code
){
	guint i;

	for (i = 0; i < self->actions->len; i++) {
		Action *a;
		guint b;

		a = (Action *)g_ptr_array_index(self->actions, i);
		for (b = 0; b < a->bindings->len; b++) {
			Binding *binding;

			binding = &g_array_index(a->bindings, Binding, b);
			if (binding->device == device && binding->code == code)
				return TRUE;
		}
	}
	return FALSE;
}

/*
 * poll_raw:
 * Samples every raw key and mouse button and notes a fresh press of one
 * no action binds (Shift, Control, Alt and Super are held for running and
 * sneaking, never a command to stop; a bound key already makes its
 * action's press, which the macros handle themselves: a slot's key
 * toggles its macro).
 */
static void
poll_raw(LfInput *self)
{
	gint code;

	self->raw_pressed = FALSE;
	for (code = 0; code < LF_INPUT_RAW_CODES; code++) {
		gboolean down;

		/* the codes between printable and function keys are not keys */
		if (code < 32 || (code > 96 && code < 256))
			continue;
		down = input_held(self, LF_INPUT_DEVICE_KEY, code);
		if (down && !self->raw_down[code] && !(code >= 340 && code <= 347) &&
		    !raw_is_bound(self, LF_INPUT_DEVICE_KEY, code))
			self->raw_pressed = TRUE;
		self->raw_down[code] = down ? 1 : 0;
	}
	for (code = 0; code < LF_INPUT_RAW_MOUSE; code++) {
		gboolean down;

		down = input_held(self, LF_INPUT_DEVICE_MOUSE, code);
		if (down && !self->raw_mouse_down[code] && !raw_is_bound(self, LF_INPUT_DEVICE_MOUSE, code))
			self->raw_pressed = TRUE;
		self->raw_mouse_down[code] = down ? 1 : 0;
	}
}

gboolean
lf_input_was_raw_pressed(LfInput *self)
{
	g_return_val_if_fail(LF_IS_INPUT(self), FALSE);
	return self->raw_pressed;
}

void
lf_input_poll(LfInput *self)
{
	/* the pad buttons chords hold this poll (at most one per chord) */
	Binding claimed[64];
	guint n_claimed;
	guint i;

	g_return_if_fail(LF_IS_INPUT(self));

	/* chunk 0 (G7): the raw keys */
	poll_raw(self);

	/* chunk 1: which gamepad buttons an active chord claims */
	n_claimed = 0;
	for (i = 0; i < self->actions->len && n_claimed < G_N_ELEMENTS(claimed); i++) {
		Action *a;
		guint b;

		a = (Action *)g_ptr_array_index(self->actions, i);
		for (b = 0; b < a->bindings->len && n_claimed < G_N_ELEMENTS(claimed); b++) {
			Binding *binding;

			binding = &g_array_index(a->bindings, Binding, b);
			if (binding->mod_code >= 0 &&
			    (binding->device == LF_INPUT_DEVICE_KEY || self->gamepad_enabled) &&
			    input_held(self, binding->device, binding->mod_code) &&
			    input_held(self, binding->device, binding->code))
				claimed[n_claimed++] = *binding;
		}
	}

	/* chunk 2: every action's state, the hook for its changes */
	for (i = 0; i < self->actions->len; i++) {
		Action *a;
		gboolean down;
		guint b;

		a = (Action *)g_ptr_array_index(self->actions, i);
		down = FALSE;
		for (b = 0; b < a->bindings->len && !down; b++)
			down = binding_down(self, a, &g_array_index(a->bindings, Binding, b),
			                    claimed, n_claimed);
		/* the gaps unit: held by another program, bound or not */
		if (!down && g_hash_table_size(self->held) > 0 && g_hash_table_contains(self->held, a->name))
			down = TRUE;

		a->pressed = FALSE;
		if (down == a->down)
			continue;

		a->down = down;
		a->pressed = down;
		/* M8: the device of this press (the first binding held) */
		if (down) {
			for (b = 0; b < a->bindings->len; b++) {
				Binding *binding;

				binding = &g_array_index(a->bindings, Binding, b);
				if (binding_down(self, a, binding, claimed, n_claimed)) {
					self->last_device = binding->device;
					break;
				}
			}
		}

		/* a consumed change is invisible to the game */
		if (self->hooks != NULL &&
		    lf_hook_bus_get_handler_count(self->hooks, LF_HOOK_INPUT_ACTION) > 0) {
			g_autoptr(LfHookEvent) event = NULL;

			event = lf_hook_event_new(LF_HOOK_INPUT_ACTION);
			lf_hook_event_set_string(event, "action", a->name);
			lf_hook_event_set_boolean(event, "pressed", down);
			if (lf_hook_bus_emit(self->hooks, event))
				a->pressed = FALSE;
		}
	}

	/*
	 * M7 acceptance: the analog sticks.  An injected lean wins; the
	 * real gamepad is read only through the real reader (a test reader
	 * stands for every device); a switched-off controller reads 0.
	 */
	for (i = 0; i < LF_INPUT_STICK_AXES; i++) {
		gfloat value;

		value = 0.0f;
		if (self->stick_polls[i] > 0) {
			value = self->stick_injected[i];
			self->stick_polls[i]--;
		} else if (self->reader == real_reader && grl_input_is_gamepad_available(0)) {
			value = grl_input_get_gamepad_axis_movement(0, (GrlGamepadAxis)i);
		}
		self->sticks[i] = self->gamepad_enabled && isfinite(value) ? CLAMP(value, -1.0f, 1.0f)
		                                                          : 0.0f;
	}

	/* M8: presses an action bar or a macro made (no key, no hook: a
	 * macro's own press must not cancel the macro) */
	for (i = 0; i < self->triggered->len; i++) {
		Action *a;

		a = find_action(self, (const gchar *)g_ptr_array_index(self->triggered, i));
		if (a != NULL && !a->down)
			a->pressed = TRUE;
	}
	g_ptr_array_set_size(self->triggered, 0);

	/* M8: a stick leaning past the dead zone makes the gamepad the device */
	for (i = 0; i < LF_INPUT_STICK_AXES; i++) {
		if (fabsf(self->sticks[i]) > self->deadzone && self->stick_polls[i] == 0 &&
		    self->reader == real_reader)
			self->last_device = LF_INPUT_DEVICE_GAMEPAD;
	}

	/* injected inputs age one poll; spent ones are let go */
	for (i = self->injected->len; i > 0; i--) {
		Injected *held;

		held = &g_array_index(self->injected, Injected, i - 1u);
		if (--held->polls == 0)
			g_array_remove_index(self->injected, i - 1u);
	}
}

gboolean
lf_input_is_down(
	LfInput     *self,
	const gchar *action
){
	Action *a;

	g_return_val_if_fail(LF_IS_INPUT(self), FALSE);

	a = find_action(self, action);
	return a != NULL && a->down;
}

gboolean
lf_input_was_pressed(
	LfInput     *self,
	const gchar *action
){
	Action *a;

	g_return_val_if_fail(LF_IS_INPUT(self), FALSE);

	a = find_action(self, action);
	return a != NULL && a->pressed;
}

guint
lf_input_get_binding_count(
	LfInput     *self,
	const gchar *action
){
	Action *a;

	g_return_val_if_fail(LF_IS_INPUT(self), 0);

	a = find_action(self, action);
	return a != NULL ? a->bindings->len : 0;
}

/*
 * lf_input_get_stick:
 * The value lf_input_poll() sampled; axes outside 0 .. 3 read 0.
 */
gfloat
lf_input_get_stick(
	LfInput *self,
	gint     axis
){
	g_return_val_if_fail(LF_IS_INPUT(self), 0.0f);

	if (axis < 0 || axis >= LF_INPUT_STICK_AXES)
		return 0.0f;
	return self->sticks[axis];
}

/*
 * lf_input_inject_stick:
 * Non-finite values hold the stick centred.
 */
void
lf_input_inject_stick(
	LfInput *self,
	gint     axis,
	gfloat   value,
	guint    polls
){
	g_return_if_fail(LF_IS_INPUT(self));

	if (axis < 0 || axis >= LF_INPUT_STICK_AXES)
		return;
	self->stick_injected[axis] = isfinite(value) ? CLAMP(value, -1.0f, 1.0f) : 0.0f;
	self->stick_polls[axis] = MAX(polls, 1u);
}

gboolean
lf_input_get_gamepad_enabled(LfInput *self)
{
	g_return_val_if_fail(LF_IS_INPUT(self), FALSE);

	return self->gamepad_enabled;
}

gfloat
lf_input_get_deadzone(LfInput *self)
{
	g_return_val_if_fail(LF_IS_INPUT(self), 0.0f);

	return self->deadzone;
}

/*
 * lf_input_trigger:
 * Queued for the next poll; an unknown action is refused.
 */
gboolean
lf_input_trigger(
	LfInput     *self,
	const gchar *action
){
	g_return_val_if_fail(LF_IS_INPUT(self), FALSE);
	g_return_val_if_fail(action != NULL, FALSE);

	if (find_action(self, action) == NULL)
		return FALSE;
	g_ptr_array_add(self->triggered, g_strdup(action));
	return TRUE;
}

gboolean
lf_input_set_held(
	LfInput     *self,
	const gchar *action,
	gboolean     down
){
	g_return_val_if_fail(LF_IS_INPUT(self), FALSE);
	g_return_val_if_fail(action != NULL, FALSE);

	if (find_action(self, action) == NULL)
		return FALSE;
	if (down)
		g_hash_table_add(self->held, g_strdup(action));
	else
		g_hash_table_remove(self->held, action);
	return TRUE;
}

gboolean
lf_input_is_held(
	LfInput     *self,
	const gchar *action
){
	g_return_val_if_fail(LF_IS_INPUT(self), FALSE);
	return action != NULL && g_hash_table_contains(self->held, action);
}

void
lf_input_release_held(LfInput *self)
{
	g_return_if_fail(LF_IS_INPUT(self));
	g_hash_table_remove_all(self->held);
}

gboolean
lf_input_has_action(
	LfInput     *self,
	const gchar *action
){
	g_return_val_if_fail(LF_IS_INPUT(self), FALSE);
	return action != NULL && find_action(self, action) != NULL;
}

LfInputDevice
lf_input_get_last_device(LfInput *self)
{
	g_return_val_if_fail(LF_IS_INPUT(self), LF_INPUT_DEVICE_KEY);
	return self->last_device;
}

void
lf_input_set_last_device(
	LfInput       *self,
	LfInputDevice  device
){
	g_return_if_fail(LF_IS_INPUT(self));
	self->last_device = device;
}

gchar *
lf_input_gamepad_name(gint code)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS(pad_names); i++) {
		if (pad_names[i].code == code)
			return g_strdup(pad_names[i].name);
	}
	return NULL;
}

/*
 * lf_input_set_pad_ui_mode:
 * Takes effect at the next poll.
 */
void
lf_input_set_pad_ui_mode(
	LfInput  *self,
	gboolean  ui_mode
){
	g_return_if_fail(LF_IS_INPUT(self));

	self->pad_ui_mode = ui_mode;
}

gboolean
lf_input_get_pad_ui_mode(LfInput *self)
{
	g_return_val_if_fail(LF_IS_INPUT(self), FALSE);

	return self->pad_ui_mode;
}
