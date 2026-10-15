/*
 * lf-smf-info.c - strict Standard MIDI File parser and statistics
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Follows the MIDI Association's "Standard MIDI Files 1.0" layout:
 *   "MThd" u32 6, u16 format, u16 tracks, u16 division (big-endian)
 *   per track: "MTrk" u32 length, then events
 *   event: VLQ delta, status (running status allowed for channel
 *   messages), data; 0xFF type VLQ-length data; 0xF0/0xF7 VLQ-length
 *   data
 * Any other chunk, trailing bytes, a missing or early end-of-track or
 * a data byte without status is rejected: this parser exists to prove
 * our own HMI conversions are well formed, so it is strict.
 */

#include "librefall.h"

#include <string.h>

#define SMF_CHANNELS  (16)
#define SMF_PROGRAMS  (128)

typedef struct {
	guint32  tick;
	guint32  tempo;
} SmfTempo;

struct _LfSmfInfo {
	GObject     parent_instance;

	guint       format;
	guint       tracks;
	guint       division;
	guint       events;
	guint32     length;
	GArray     *tempos;      /* SmfTempo, sorted by tick */
	guint       notes[SMF_CHANNELS];
	guint       program_notes[SMF_CHANNELS][SMF_PROGRAMS];
	guint       hanging;
	GPtrArray  *markers;     /* gchar* */
};

G_DEFINE_FINAL_TYPE(LfSmfInfo, lf_smf_info, G_TYPE_OBJECT)

static void
lf_smf_info_finalize(GObject *object)
{
	LfSmfInfo *self;

	self = LF_SMF_INFO(object);
	g_clear_pointer(&self->tempos, g_array_unref);
	g_clear_pointer(&self->markers, g_ptr_array_unref);

	G_OBJECT_CLASS(lf_smf_info_parent_class)->finalize(object);
}

static void
lf_smf_info_class_init(LfSmfInfoClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_smf_info_finalize;
}

static void
lf_smf_info_init(LfSmfInfo *self)
{
	self->tempos = g_array_new(FALSE, FALSE, sizeof(SmfTempo));
	self->markers = g_ptr_array_new_with_free_func(g_free);
}

/* a big-endian cursor over one chunk; reads past the end fail */
typedef struct {
	const guint8 *data;
	gsize         length;
	gsize         pos;
	gboolean      failed;
} SmfCursor;

static guint8
cursor_u8(SmfCursor *c)
{
	if (c->pos >= c->length) {
		c->failed = TRUE;
		return 0;
	}
	return c->data[c->pos++];
}

static guint32
cursor_be(
	SmfCursor *c,
	guint      bytes
){
	guint32 v;
	guint i;

	v = 0;
	for (i = 0; i < bytes; i++)
		v = (v << 8) | cursor_u8(c);
	return v;
}

/* VLQ of at most four bytes */
static gboolean
cursor_vlq(
	SmfCursor *c,
	guint32   *value
){
	guint32 v;
	guint i;

	v = 0;
	for (i = 0; i < 4; i++) {
		guint8 b;

		b = cursor_u8(c);
		if (c->failed)
			return FALSE;
		v = (v << 7) | (guint32)(b & 0x7F);
		if ((b & 0x80) == 0) {
			*value = v;
			return TRUE;
		}
	}
	return FALSE;
}

static gboolean
smf_error(
	guint         track,
	gsize         offset,
	const gchar  *what,
	GError      **error
){
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
	            "SMF track %u: %s at chunk offset %" G_GSIZE_FORMAT, track, what, offset);
	return FALSE;
}

/*
 * parse_track:
 * Walks one MTrk chunk, accumulating statistics; the end-of-track
 * event must be the last thing in the chunk.
 */
static gboolean
parse_track(
	LfSmfInfo     *self,
	guint          index,
	const guint8  *data,
	gsize          length,
	GError       **error
){
	SmfCursor c;
	guint32 tick;
	guint8 running;
	guint8 program[SMF_CHANNELS];
	guint16 active[SMF_CHANNELS][128];
	guint ch;
	guint key;

	memset(&c, 0, sizeof(c));
	c.data = data;
	c.length = length;
	tick = 0;
	running = 0;
	memset(program, 0, sizeof(program));
	memset(active, 0, sizeof(active));

	for (;;) {
		guint32 delta;
		gsize at;
		guint8 status;

		at = c.pos;
		if (c.pos >= c.length)
			return smf_error(index, at, "missing end of track", error);
		if (!cursor_vlq(&c, &delta))
			return smf_error(index, at, "bad delta time", error);
		if (tick + delta < tick)
			return smf_error(index, at, "time overflow", error);
		tick += delta;
		self->events++;

		status = cursor_u8(&c);
		if (status < 0x80) {
			if (running == 0)
				return smf_error(index, at, "data byte without running status", error);
			status = running;
			c.pos--;
		}

		if (status < 0xF0) {
			guint8 d1;
			guint8 d2;

			running = status;
			ch = status & 0x0F;
			d1 = cursor_u8(&c);
			d2 = 0;
			if ((status & 0xF0) != 0xC0 && (status & 0xF0) != 0xD0)
				d2 = cursor_u8(&c);
			if (d1 >= 0x80 || d2 >= 0x80)
				return smf_error(index, at, "status byte inside a channel message", error);

			/* a note-on with velocity 0 is a note-off */
			switch ((status & 0xF0) == 0x90 && d2 == 0 ? 0x80 : (status & 0xF0)) {
			case 0x90:
				self->notes[ch]++;
				self->program_notes[ch][program[ch]]++;
				if (active[ch][d1] < G_MAXUINT16)
					active[ch][d1]++;
				break;
			case 0x80:
				if (active[ch][d1] > 0)
					active[ch][d1]--;
				break;
			case 0xC0:
				program[ch] = d1;
				break;
			default:
				break;
			}
		} else if (status == 0xFF) {
			guint8 type;
			guint32 len;
			const guint8 *payload;

			type = cursor_u8(&c);
			if (!cursor_vlq(&c, &len) || len > c.length - c.pos)
				return smf_error(index, at, "bad meta event length", error);
			payload = c.data + c.pos;
			c.pos += len;

			if (type == 0x2F) {
				if (len != 0)
					return smf_error(index, at, "end of track with data", error);
				if (c.pos != c.length)
					return smf_error(index, at, "events after end of track", error);
				self->length = MAX(self->length, tick);
				break;
			} else if (type == 0x51) {
				SmfTempo t;

				if (len != 3)
					return smf_error(index, at, "tempo event is not 3 bytes", error);
				t.tick = tick;
				t.tempo = ((guint32)payload[0] << 16) | ((guint32)payload[1] << 8) | payload[2];
				if (t.tempo == 0)
					return smf_error(index, at, "zero tempo", error);
				g_array_append_val(self->tempos, t);
			} else if (type == 0x06) {
				g_ptr_array_add(self->markers, g_strndup((const gchar *)payload, len));
			}
		} else if (status == 0xF0 || status == 0xF7) {
			guint32 len;

			running = 0;
			if (!cursor_vlq(&c, &len) || len > c.length - c.pos)
				return smf_error(index, at, "bad sysex length", error);
			c.pos += len;
		} else {
			return smf_error(index, at, "system message in a file", error);
		}

		if (c.failed)
			return smf_error(index, at, "truncated event", error);
	}

	for (ch = 0; ch < SMF_CHANNELS; ch++) {
		for (key = 0; key < 128; key++)
			self->hanging += active[ch][key];
	}
	return TRUE;
}

static gint
tempo_compare(
	gconstpointer a,
	gconstpointer b
){
	const SmfTempo *x;
	const SmfTempo *y;

	x = (const SmfTempo *)a;
	y = (const SmfTempo *)b;
	if (x->tick != y->tick)
		return x->tick < y->tick ? -1 : 1;
	return 0;
}

LfSmfInfo *
lf_smf_info_new_from_bytes(
	GBytes  *smf,
	GError **error
){
	g_autoptr(LfSmfInfo) self = NULL;
	SmfCursor c;
	guint32 header;
	guint i;

	g_return_val_if_fail(smf != NULL, NULL);

	memset(&c, 0, sizeof(c));
	c.data = (const guint8 *)g_bytes_get_data(smf, &c.length);
	if (c.length < 14 || memcmp(c.data, "MThd", 4) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "SMF: missing MThd header");
		return NULL;
	}
	c.pos = 4;
	header = cursor_be(&c, 4);
	if (header != 6) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "SMF: header length %u is not 6", header);
		return NULL;
	}

	self = (LfSmfInfo *)g_object_new(LF_TYPE_SMF_INFO, NULL);
	self->format = cursor_be(&c, 2);
	self->tracks = cursor_be(&c, 2);
	self->division = cursor_be(&c, 2);
	if (self->format > 2 || self->tracks == 0 || (self->format == 0 && self->tracks != 1)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "SMF: format %u with %u tracks", self->format, self->tracks);
		return NULL;
	}
	if (self->division == 0 || (self->division & 0x8000) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "SMF: unsupported division 0x%04x", self->division);
		return NULL;
	}

	for (i = 0; i < self->tracks; i++) {
		guint32 length;
		gsize start;

		if (c.length - c.pos < 8 || memcmp(c.data + c.pos, "MTrk", 4) != 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "SMF: track %u: missing MTrk chunk", i);
			return NULL;
		}
		c.pos += 4;
		length = cursor_be(&c, 4);
		start = c.pos;
		if (length > c.length - start) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "SMF: track %u: chunk length %u past the end", i, length);
			return NULL;
		}
		if (!parse_track(self, i, c.data + start, length, error))
			return NULL;
		c.pos = start + length;
	}
	if (c.pos != c.length) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "SMF: %" G_GSIZE_FORMAT " bytes after the last track",
		            c.length - c.pos);
		return NULL;
	}

	g_array_sort(self->tempos, tempo_compare);
	return (LfSmfInfo *)g_steal_pointer(&self);
}

guint
lf_smf_info_get_format(LfSmfInfo *self)
{
	g_return_val_if_fail(LF_IS_SMF_INFO(self), 0);
	return self->format;
}

guint
lf_smf_info_get_track_count(LfSmfInfo *self)
{
	g_return_val_if_fail(LF_IS_SMF_INFO(self), 0);
	return self->tracks;
}

guint
lf_smf_info_get_division(LfSmfInfo *self)
{
	g_return_val_if_fail(LF_IS_SMF_INFO(self), 0);
	return self->division;
}

guint
lf_smf_info_get_initial_tempo(LfSmfInfo *self)
{
	g_return_val_if_fail(LF_IS_SMF_INFO(self), 0);
	if (self->tempos->len > 0 && g_array_index(self->tempos, SmfTempo, 0).tick == 0)
		return g_array_index(self->tempos, SmfTempo, 0).tempo;
	return LF_SMF_DEFAULT_TEMPO;
}

guint
lf_smf_info_get_event_count(LfSmfInfo *self)
{
	g_return_val_if_fail(LF_IS_SMF_INFO(self), 0);
	return self->events;
}

guint
lf_smf_info_get_length(LfSmfInfo *self)
{
	g_return_val_if_fail(LF_IS_SMF_INFO(self), 0);
	return self->length;
}

/* integrates the tempo map from tick 0 to the end of the song */
gdouble
lf_smf_info_get_duration(LfSmfInfo *self)
{
	gdouble seconds;
	guint32 tick;
	guint32 tempo;
	guint i;

	g_return_val_if_fail(LF_IS_SMF_INFO(self), 0.0);

	seconds = 0.0;
	tick = 0;
	tempo = LF_SMF_DEFAULT_TEMPO;
	for (i = 0; i < self->tempos->len; i++) {
		const SmfTempo *t;
		guint32 until;

		t = &g_array_index(self->tempos, SmfTempo, i);
		until = MIN(t->tick, self->length);
		if (until > tick) {
			seconds += (gdouble)(until - tick) * tempo / 1e6 / self->division;
			tick = until;
		}
		tempo = t->tempo;
	}
	if (self->length > tick)
		seconds += (gdouble)(self->length - tick) * tempo / 1e6 / self->division;
	return seconds;
}

guint
lf_smf_info_get_note_count(
	LfSmfInfo *self,
	gint       channel
){
	guint total;
	guint i;

	g_return_val_if_fail(LF_IS_SMF_INFO(self), 0);
	if (channel >= SMF_CHANNELS)
		return 0;
	if (channel >= 0)
		return self->notes[channel];
	total = 0;
	for (i = 0; i < SMF_CHANNELS; i++)
		total += self->notes[i];
	return total;
}

guint
lf_smf_info_get_program_note_count(
	LfSmfInfo *self,
	guint      channel,
	guint      program
){
	g_return_val_if_fail(LF_IS_SMF_INFO(self), 0);
	if (channel >= SMF_CHANNELS || program >= SMF_PROGRAMS)
		return 0;
	return self->program_notes[channel][program];
}

guint
lf_smf_info_get_hanging_note_count(LfSmfInfo *self)
{
	g_return_val_if_fail(LF_IS_SMF_INFO(self), 0);
	return self->hanging;
}

guint
lf_smf_info_get_marker_count(
	LfSmfInfo   *self,
	const gchar *text
){
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_SMF_INFO(self), 0);
	if (text == NULL)
		return self->markers->len;
	count = 0;
	for (i = 0; i < self->markers->len; i++) {
		if (g_strcmp0((const gchar *)g_ptr_array_index(self->markers, i), text) == 0)
			count++;
	}
	return count;
}
