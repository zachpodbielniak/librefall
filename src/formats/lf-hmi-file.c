/*
 * lf-hmi-file.c - HMI (Human Machine Interfaces SOS) song reader and
 *                 HMI to Standard MIDI File converter
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Written from public descriptions of the HMI format (WildMIDI's HMI
 * loader, the HMI/HMP notes collected by the ModdingWiki and by the
 * Descent and Daggerfall communities) and verified against every
 * record of Daggerfall's MIDI.BSA; see docs/formats/hmi.org.  No code
 * was copied.
 *
 * Song layout (little-endian):
 *   0x000  "HMI-MIDISONG061595" (any "HMI-MIDISONG" version accepted)
 *   0x0D4  u16 timebase in ticks per second (120)
 *   0x0E4  u16 track count
 *   0x172  u32 offset of each track, from the start of the song
 * Track layout:
 *   +0x00  "HMI-MIDITRACK"
 *   +0x57  u32 track header length; events start at offset + length
 *          and run to the next track (the last track to the end of the
 *          song, which carries a 16-byte trailer after its events)
 * Events: MIDI-style variable-length delta time, then a status byte
 * (running status allowed) and its data, except:
 *   0x9n key velocity [duration]  a note-on with velocity > 0 is
 *                                 followed by its length in ticks
 *                                 (variable-length); there is no
 *                                 matching note-off
 *   0xFE sub ...                  SOS driver event: sub 0x10 is
 *                                 followed by 2 bytes, a length byte n
 *                                 and n + 4 more bytes; sub 0x15 (loop
 *                                 end) by 6 bytes; anything else
 *                                 (0x12, 0x13, 0x14 loop start) by 2
 *   0xFF 0x2F 0x00                end of track, as in SMF
 */

#include "librefall.h"
#include "formats/lf-bin-reader-private.h"

#include <string.h>

#define HMI_SIGNATURE          "HMI-MIDISONG"
#define HMI_TRACK_SIGNATURE    "HMI-MIDITRACK"
#define HMI_OFFSET_TIMEBASE    (0xD4)
#define HMI_OFFSET_TRACKS      (0xE4)
#define HMI_OFFSET_TRACK_TABLE (0x172)
#define HMI_TRACK_HEADER_LEN   (0x57)
#define HMI_MAX_TRACKS         (128)

/* SOS driver controllers, undefined in General MIDI */
#define HMI_CC_DRIVER_FIRST    (102)
#define HMI_CC_DRIVER_LAST     (119)

#define HMI_FE_BRANCH_DATA     (0x10)
#define HMI_FE_LOOP_START      (0x14)
#define HMI_FE_LOOP_END        (0x15)

typedef enum {
	HMI_EVENT_CHANNEL,      /* any channel message except a sounding note-on */
	HMI_EVENT_NOTE,         /* note-on with a duration */
	HMI_EVENT_META,
	HMI_EVENT_SYSEX,
	HMI_EVENT_LOOP_START,
	HMI_EVENT_LOOP_END,
	HMI_EVENT_DRIVER        /* other 0xFE events: not converted */
} HmiEventKind;

typedef struct {
	guint32       time;
	guint32       duration;      /* HMI_EVENT_NOTE */
	HmiEventKind  kind;
	guint8        status;        /* channel status, 0xFF, 0xF0 or 0xF7 */
	guint8        data[2];       /* channel data; data[0] = meta type */
	gsize         payload;       /* meta/sysex payload offset in the song */
	guint32       payload_len;
} HmiEvent;

typedef struct {
	GArray   *events;            /* HmiEvent */
	guint32   end_time;          /* time of the end-of-track event */
} HmiTrack;

struct _LfHmiFile {
	GObject     parent_instance;

	GBytes     *bytes;
	guint       ticks_per_second;
	GPtrArray  *tracks;          /* HmiTrack */
	guint       notes;
	guint32     length;
	gint        loop_start;
	gint        loop_end;
};

G_DEFINE_FINAL_TYPE(LfHmiFile, lf_hmi_file, G_TYPE_OBJECT)

static void
hmi_track_free(HmiTrack *track)
{
	g_array_unref(track->events);
	g_free(track);
}

static void
lf_hmi_file_finalize(GObject *object)
{
	LfHmiFile *self;

	self = LF_HMI_FILE(object);
	g_clear_pointer(&self->bytes, g_bytes_unref);
	g_clear_pointer(&self->tracks, g_ptr_array_unref);

	G_OBJECT_CLASS(lf_hmi_file_parent_class)->finalize(object);
}

static void
lf_hmi_file_class_init(LfHmiFileClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_hmi_file_finalize;
}

static void
lf_hmi_file_init(LfHmiFile *self)
{
	self->tracks = g_ptr_array_new_with_free_func((GDestroyNotify)hmi_track_free);
	self->loop_start = -1;
	self->loop_end = -1;
}

/* data bytes in a channel message per status nibble (0 for none) */
static guint
channel_data_length(guint8 status)
{
	switch (status & 0xF0) {
	case 0xC0:
	case 0xD0:
		return 1;
	default:
		return 2;
	}
}

/*
 * read_vlq:
 * A MIDI variable-length quantity: seven bits per byte, most
 * significant first, bit 7 set on every byte but the last.  At most
 * four bytes (28 bits), as in SMF.
 */
static gboolean
read_vlq(
	LfBinReader *r,
	guint32     *value
){
	guint32 v;
	guint i;

	v = 0;
	for (i = 0; i < 4; i++) {
		guint8 b;

		b = lf_bin_reader_u8(r);
		if (!lf_bin_reader_ok(r))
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
bad_event(
	guint         track,
	gsize         offset,
	const gchar  *what,
	GError      **error
){
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
	            "HMI track %u: %s at offset %" G_GSIZE_FORMAT, track, what, offset);
	return FALSE;
}

/*
 * parse_track:
 * Decodes the events of track @index from @start up to @end into
 * @track, stopping at the end-of-track meta event (required).
 */
static gboolean
parse_track(
	LfHmiFile    *self,
	guint         index,
	gsize         start,
	gsize         end,
	HmiTrack     *track,
	GError      **error
){
	const guint8 *data;
	LfBinReader r;
	guint32 time;
	guint8 running;

	data = (const guint8 *)g_bytes_get_data(self->bytes, NULL);
	lf_bin_reader_init(&r, data + start, end - start);
	time = 0;
	running = 0;

	for (;;) {
		HmiEvent ev;
		guint32 delta;
		gsize at;
		guint8 status;

		at = start + lf_bin_reader_tell(&r);
		if (lf_bin_reader_remaining(&r) == 0)
			return bad_event(index, at, "missing end of track", error);
		if (!read_vlq(&r, &delta))
			return bad_event(index, at, "bad delta time", error);
		if (time + delta < time)
			return bad_event(index, at, "time overflow", error);
		time += delta;

		memset(&ev, 0, sizeof(ev));
		ev.time = time;

		/* status byte, or running status */
		status = lf_bin_reader_u8(&r);
		if (status < 0x80) {
			if (running == 0)
				return bad_event(index, at, "data byte without running status", error);
			status = running;
			lf_bin_reader_seek(&r, lf_bin_reader_tell(&r) - 1);
		}
		ev.status = status;

		if (status < 0xF0) {
			guint n;
			guint i;

			running = status;
			n = channel_data_length(status);
			for (i = 0; i < n; i++) {
				ev.data[i] = lf_bin_reader_u8(&r);
				if (ev.data[i] >= 0x80)
					return bad_event(index, at, "status byte inside a channel message", error);
			}
			ev.kind = HMI_EVENT_CHANNEL;
			if ((status & 0xF0) == 0x90 && ev.data[1] > 0) {
				ev.kind = HMI_EVENT_NOTE;
				if (!read_vlq(&r, &ev.duration))
					return bad_event(index, at, "bad note duration", error);
				self->notes++;
				if (time + ev.duration > self->length)
					self->length = time + ev.duration;
			}
		} else if (status == 0xFF) {
			guint32 len;

			ev.kind = HMI_EVENT_META;
			ev.data[0] = lf_bin_reader_u8(&r);
			if (!read_vlq(&r, &len))
				return bad_event(index, at, "bad meta event length", error);
			ev.payload = start + lf_bin_reader_tell(&r);
			ev.payload_len = len;
			if (lf_bin_reader_bytes(&r, len) == NULL && len > 0)
				return bad_event(index, at, "truncated meta event", error);
			if (ev.data[0] == 0x2F) {
				track->end_time = time;
				if (time > self->length)
					self->length = time;
				return TRUE;
			}
		} else if (status == 0xF0 || status == 0xF7) {
			guint32 len;

			running = 0;
			ev.kind = HMI_EVENT_SYSEX;
			if (!read_vlq(&r, &len))
				return bad_event(index, at, "bad sysex length", error);
			ev.payload = start + lf_bin_reader_tell(&r);
			ev.payload_len = len;
			if (lf_bin_reader_bytes(&r, len) == NULL && len > 0)
				return bad_event(index, at, "truncated sysex", error);
		} else if (status == 0xFE) {
			guint8 sub;
			gsize skip;

			sub = lf_bin_reader_u8(&r);
			if (sub == HMI_FE_BRANCH_DATA) {
				(void)lf_bin_reader_u16(&r);
				skip = (gsize)lf_bin_reader_u8(&r) + 4;
			} else if (sub == HMI_FE_LOOP_END) {
				skip = 6;
			} else {
				skip = 2;
			}
			if (!lf_bin_reader_skip(&r, skip))
				return bad_event(index, at, "truncated driver event", error);
			if (sub == HMI_FE_LOOP_START) {
				ev.kind = HMI_EVENT_LOOP_START;
				if (self->loop_start < 0 || (gint)time < self->loop_start)
					self->loop_start = (gint)time;
			} else if (sub == HMI_FE_LOOP_END) {
				ev.kind = HMI_EVENT_LOOP_END;
				if ((gint)time > self->loop_end)
					self->loop_end = (gint)time;
			} else {
				ev.kind = HMI_EVENT_DRIVER;
			}
			ev.data[0] = sub;
		} else {
			return bad_event(index, at, "unsupported status byte", error);
		}

		if (!lf_bin_reader_ok(&r))
			return bad_event(index, at, "truncated event", error);
		if (ev.kind != HMI_EVENT_META || ev.data[0] != 0x2F)
			g_array_append_val(track->events, ev);
		if (time > self->length)
			self->length = time;
	}
}

LfHmiFile *
lf_hmi_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
){
	g_autoptr(LfHmiFile) self = NULL;
	g_autofree guint32 *offsets = NULL;
	const guint8 *data;
	gsize length;
	LfBinReader r;
	guint count;
	guint i;

	g_return_val_if_fail(bytes != NULL, NULL);

	data = (const guint8 *)g_bytes_get_data(bytes, &length);
	if (length < HMI_OFFSET_TRACK_TABLE ||
	    memcmp(data, HMI_SIGNATURE, strlen(HMI_SIGNATURE)) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "HMI: missing \"" HMI_SIGNATURE "\" signature");
		return NULL;
	}

	self = (LfHmiFile *)g_object_new(LF_TYPE_HMI_FILE, NULL);
	self->bytes = g_bytes_ref(bytes);

	lf_bin_reader_init(&r, data, length);
	lf_bin_reader_seek(&r, HMI_OFFSET_TIMEBASE);
	self->ticks_per_second = lf_bin_reader_u16(&r);
	lf_bin_reader_seek(&r, HMI_OFFSET_TRACKS);
	count = lf_bin_reader_u16(&r);
	if (self->ticks_per_second == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "HMI: zero timebase");
		return NULL;
	}
	if (count == 0 || count > HMI_MAX_TRACKS) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "HMI: invalid track count %u", count);
		return NULL;
	}

	/* track table; tracks must be in file order so each ends at the next */
	offsets = g_new0(guint32, count + 1);
	lf_bin_reader_seek(&r, HMI_OFFSET_TRACK_TABLE);
	for (i = 0; i < count; i++)
		offsets[i] = lf_bin_reader_u32(&r);
	if (!lf_bin_reader_check(&r, "HMI track table", error))
		return NULL;
	offsets[count] = (guint32)MIN(length, (gsize)G_MAXUINT32);
	for (i = 0; i < count; i++) {
		if (offsets[i] < lf_bin_reader_tell(&r) || offsets[i] >= offsets[i + 1]) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "HMI: track %u offset %u out of order or range", i, offsets[i]);
			return NULL;
		}
	}

	for (i = 0; i < count; i++) {
		HmiTrack *track;
		guint32 header;
		gsize start;

		if ((gsize)offsets[i] + HMI_TRACK_HEADER_LEN + 4 > offsets[i + 1] ||
		    memcmp(data + offsets[i], HMI_TRACK_SIGNATURE, strlen(HMI_TRACK_SIGNATURE)) != 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "HMI: track %u lacks the \"" HMI_TRACK_SIGNATURE "\" header", i);
			return NULL;
		}
		lf_bin_reader_seek(&r, (gsize)offsets[i] + HMI_TRACK_HEADER_LEN);
		header = lf_bin_reader_u32(&r);
		start = (gsize)offsets[i] + header;
		if (header < HMI_TRACK_HEADER_LEN + 4 || start >= offsets[i + 1]) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "HMI: track %u header length %u out of range", i, header);
			return NULL;
		}

		track = g_new0(HmiTrack, 1);
		track->events = g_array_new(FALSE, TRUE, sizeof(HmiEvent));
		g_ptr_array_add(self->tracks, track);
		if (!parse_track(self, i, start, offsets[i + 1], track, error))
			return NULL;
	}

	return (LfHmiFile *)g_steal_pointer(&self);
}

LfHmiFile *
lf_hmi_file_new_from_file(
	const gchar  *path,
	GError      **error
){
	g_autoptr(GMappedFile) mapped = NULL;
	g_autoptr(GBytes) bytes = NULL;

	g_return_val_if_fail(path != NULL, NULL);

	mapped = g_mapped_file_new(path, FALSE, error);
	if (mapped == NULL)
		return NULL;
	bytes = g_mapped_file_get_bytes(mapped);
	return lf_hmi_file_new_from_bytes(bytes, error);
}

guint
lf_hmi_file_get_ticks_per_second(LfHmiFile *self)
{
	g_return_val_if_fail(LF_IS_HMI_FILE(self), 0);
	return self->ticks_per_second;
}

guint
lf_hmi_file_get_track_count(LfHmiFile *self)
{
	g_return_val_if_fail(LF_IS_HMI_FILE(self), 0);
	return self->tracks->len;
}

guint
lf_hmi_file_get_track_event_count(
	LfHmiFile *self,
	guint      track
){
	g_return_val_if_fail(LF_IS_HMI_FILE(self), 0);
	if (track >= self->tracks->len)
		return 0;
	return ((HmiTrack *)g_ptr_array_index(self->tracks, track))->events->len;
}

guint
lf_hmi_file_get_note_count(LfHmiFile *self)
{
	g_return_val_if_fail(LF_IS_HMI_FILE(self), 0);
	return self->notes;
}

guint
lf_hmi_file_get_length(LfHmiFile *self)
{
	g_return_val_if_fail(LF_IS_HMI_FILE(self), 0);
	return self->length;
}

gdouble
lf_hmi_file_get_duration(LfHmiFile *self)
{
	g_return_val_if_fail(LF_IS_HMI_FILE(self), 0.0);
	return (gdouble)self->length / (gdouble)self->ticks_per_second;
}

gint
lf_hmi_file_get_loop_start(LfHmiFile *self)
{
	g_return_val_if_fail(LF_IS_HMI_FILE(self), -1);
	return self->loop_start;
}

gint
lf_hmi_file_get_loop_end(LfHmiFile *self)
{
	g_return_val_if_fail(LF_IS_HMI_FILE(self), -1);
	return self->loop_end;
}

/* ------------------------------------------------------------------ */
/* SMF writer                                                          */

/*
 * SmfEvent:
 * One output event: head bytes (status and data, or 0xFF type / 0xF0),
 * then, for meta and sysex events, a length-prefixed payload.  Events
 * are sorted by (time, order, seq): order 0 note-offs, 1 everything in
 * source order, 2 note-offs of zero-length notes (which must follow
 * their note-on).
 */
typedef struct {
	guint32        time;
	guint          order;
	guint          seq;
	guint8         head[3];
	guint          head_len;
	const guint8  *payload;
	guint32        payload_len;
	gboolean       has_payload;
} SmfEvent;

static gint
smf_event_compare(
	gconstpointer a,
	gconstpointer b
){
	const SmfEvent *x;
	const SmfEvent *y;

	x = (const SmfEvent *)a;
	y = (const SmfEvent *)b;
	if (x->time != y->time)
		return x->time < y->time ? -1 : 1;
	if (x->order != y->order)
		return x->order < y->order ? -1 : 1;
	if (x->seq != y->seq)
		return x->seq < y->seq ? -1 : 1;
	return 0;
}

static void
put_be32(
	GByteArray *out,
	guint32     v
){
	guint8 b[4];

	b[0] = (guint8)(v >> 24);
	b[1] = (guint8)((v >> 16) & 0xFF);
	b[2] = (guint8)((v >> 8) & 0xFF);
	b[3] = (guint8)(v & 0xFF);
	g_byte_array_append(out, b, 4);
}

static void
put_be16(
	GByteArray *out,
	guint16     v
){
	guint8 b[2];

	b[0] = (guint8)(v >> 8);
	b[1] = (guint8)(v & 0xFF);
	g_byte_array_append(out, b, 2);
}

/* SMF variable-length quantity, most significant group first */
static void
put_vlq(
	GByteArray *out,
	guint32     v
){
	guint8 b[5];
	gint n;
	gint i;

	n = 0;
	b[n++] = (guint8)(v & 0x7F);
	v >>= 7;
	while (v > 0 && n < 5) {
		b[n++] = (guint8)((v & 0x7F) | 0x80);
		v >>= 7;
	}
	for (i = n - 1; i >= 0; i--)
		g_byte_array_append(out, &b[i], 1);
}

static void
add_event(
	GArray        *events,
	guint32        time,
	guint          order,
	const guint8  *head,
	guint          head_len,
	const guint8  *payload,
	guint32        payload_len,
	gboolean       has_payload
){
	SmfEvent ev;

	memset(&ev, 0, sizeof(ev));
	ev.time = time;
	ev.order = order;
	ev.seq = events->len;
	memcpy(ev.head, head, head_len);
	ev.head_len = head_len;
	ev.payload = payload;
	ev.payload_len = payload_len;
	ev.has_payload = has_payload;
	g_array_append_val(events, ev);
}

/*
 * write_track:
 * Sorts @events, appends end of track at @end (or after the last
 * event), and writes the MTrk chunk.  No running status is used.
 */
static void
write_track(
	GByteArray *out,
	GArray     *events,
	guint32     end
){
	gsize length_at;
	guint32 now;
	guint i;
	static const guint8 eot[3] = { 0xFF, 0x2F, 0x00 };

	g_array_sort(events, smf_event_compare);
	if (events->len > 0) {
		const SmfEvent *last;

		last = &g_array_index(events, SmfEvent, events->len - 1);
		end = MAX(end, last->time);
	}

	g_byte_array_append(out, (const guint8 *)"MTrk", 4);
	length_at = out->len;
	put_be32(out, 0);

	now = 0;
	for (i = 0; i < events->len; i++) {
		const SmfEvent *ev;

		ev = &g_array_index(events, SmfEvent, i);
		put_vlq(out, ev->time - now);
		now = ev->time;
		g_byte_array_append(out, ev->head, ev->head_len);
		if (ev->has_payload) {
			put_vlq(out, ev->payload_len);
			if (ev->payload_len > 0)
				g_byte_array_append(out, ev->payload, ev->payload_len);
		}
	}
	put_vlq(out, end - now);
	g_byte_array_append(out, eot, 3);

	/* back-patch the chunk length */
	{
		guint32 len;

		len = (guint32)(out->len - length_at - 4);
		out->data[length_at] = (guint8)(len >> 24);
		out->data[length_at + 1] = (guint8)((len >> 16) & 0xFF);
		out->data[length_at + 2] = (guint8)((len >> 8) & 0xFF);
		out->data[length_at + 3] = (guint8)(len & 0xFF);
	}
}

/*
 * convert_track:
 * Turns one HMI track into SMF events: notes become a note-on and a
 * note-off; driver controllers and driver events (loop points
 * included, see add_loop_markers()) are dropped.
 */
static void
convert_track(
	LfHmiFile  *self,
	HmiTrack   *track,
	GArray     *events
){
	const guint8 *data;
	guint i;

	data = (const guint8 *)g_bytes_get_data(self->bytes, NULL);
	for (i = 0; i < track->events->len; i++) {
		const HmiEvent *ev;
		guint8 head[3];

		ev = &g_array_index(track->events, HmiEvent, i);
		switch (ev->kind) {
		case HMI_EVENT_CHANNEL:
			if ((ev->status & 0xF0) == 0xB0 &&
			    ev->data[0] >= HMI_CC_DRIVER_FIRST && ev->data[0] <= HMI_CC_DRIVER_LAST)
				break;
			head[0] = ev->status;
			head[1] = ev->data[0];
			head[2] = ev->data[1];
			add_event(events, ev->time, 1, head, 1 + channel_data_length(ev->status),
			          NULL, 0, FALSE);
			break;

		case HMI_EVENT_NOTE:
			head[0] = ev->status;
			head[1] = ev->data[0];
			head[2] = ev->data[1];
			add_event(events, ev->time, 1, head, 3, NULL, 0, FALSE);
			head[0] = (guint8)(0x80 | (ev->status & 0x0F));
			head[2] = 0x40;
			add_event(events, ev->time + ev->duration, ev->duration == 0 ? 2 : 0,
			          head, 3, NULL, 0, FALSE);
			break;

		case HMI_EVENT_META:
			head[0] = 0xFF;
			head[1] = ev->data[0];
			add_event(events, ev->time, 1, head, 2, data + ev->payload,
			          ev->payload_len, TRUE);
			break;

		case HMI_EVENT_SYSEX:
			head[0] = ev->status;
			add_event(events, ev->time, 1, head, 1, data + ev->payload,
			          ev->payload_len, TRUE);
			break;

		case HMI_EVENT_LOOP_START:
		case HMI_EVENT_LOOP_END:
		case HMI_EVENT_DRIVER:
		default:
			break;
		}
	}
}

/*
 * add_loop_markers:
 * One "loopStart" marker at the song's loop start and one "loopEnd" at
 * its loop end, in the conductor track.  Songs with several loop
 * events (one per track, or repeated) still get a single pair: the
 * earliest start and the latest end.
 */
static void
add_loop_markers(
	LfHmiFile *self,
	GArray    *conductor
){
	guint8 head[2];

	head[0] = 0xFF;
	head[1] = 0x06;
	if (self->loop_start >= 0)
		add_event(conductor, (guint32)self->loop_start, 1, head, 2,
		          (const guint8 *)LF_HMI_LOOP_START_MARKER,
		          (guint32)strlen(LF_HMI_LOOP_START_MARKER), TRUE);
	if (self->loop_end >= 0)
		add_event(conductor, (guint32)self->loop_end, 1, head, 2,
		          (const guint8 *)LF_HMI_LOOP_END_MARKER,
		          (guint32)strlen(LF_HMI_LOOP_END_MARKER), TRUE);
}

GBytes *
lf_hmi_file_to_smf(LfHmiFile *self)
{
	g_autoptr(GByteArray) out = NULL;
	g_autoptr(GArray) conductor = NULL;
	g_autoptr(GPtrArray) tracks = NULL;
	guint32 tempo;
	guint8 head[3];
	guint8 tempo_bytes[3];
	guint i;

	g_return_val_if_fail(LF_IS_HMI_FILE(self), NULL);

	/* one SMF tick per HMI tick: µs per quarter = division / tps */
	tempo = (guint32)(((guint64)LF_HMI_SMF_DIVISION * 1000000 +
	                   self->ticks_per_second / 2) / self->ticks_per_second);
	tempo = MIN(tempo, 0xFFFFFFu);

	conductor = g_array_new(FALSE, TRUE, sizeof(SmfEvent));
	head[0] = 0xFF;
	head[1] = 0x51;
	tempo_bytes[0] = (guint8)(tempo >> 16);
	tempo_bytes[1] = (guint8)((tempo >> 8) & 0xFF);
	tempo_bytes[2] = (guint8)(tempo & 0xFF);
	add_event(conductor, 0, 0, head, 2, tempo_bytes, 3, TRUE);
	add_loop_markers(self, conductor);

	tracks = g_ptr_array_new_with_free_func((GDestroyNotify)g_array_unref);
	for (i = 0; i < self->tracks->len; i++) {
		GArray *events;

		events = g_array_new(FALSE, TRUE, sizeof(SmfEvent));
		convert_track(self, (HmiTrack *)g_ptr_array_index(self->tracks, i), events);
		g_ptr_array_add(tracks, events);
	}

	/* MThd: format 1, conductor + one track per HMI track */
	out = g_byte_array_new();
	g_byte_array_append(out, (const guint8 *)"MThd", 4);
	put_be32(out, 6);
	put_be16(out, 1);
	put_be16(out, (guint16)(self->tracks->len + 1));
	put_be16(out, LF_HMI_SMF_DIVISION);

	write_track(out, conductor, 0);
	for (i = 0; i < tracks->len; i++) {
		HmiTrack *track;

		track = (HmiTrack *)g_ptr_array_index(self->tracks, i);
		write_track(out, (GArray *)g_ptr_array_index(tracks, i), track->end_time);
	}

	return g_byte_array_free_to_bytes((GByteArray *)g_steal_pointer(&out));
}

GBytes *
lf_hmi_to_smf(
	GBytes  *hmi,
	GError **error
){
	g_autoptr(LfHmiFile) file = NULL;

	g_return_val_if_fail(hmi != NULL, NULL);

	file = lf_hmi_file_new_from_bytes(hmi, error);
	if (file == NULL)
		return NULL;
	return lf_hmi_file_to_smf(file);
}
