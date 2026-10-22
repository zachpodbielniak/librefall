/*
 * lf-wod-rivers.c - World of Daggerfall's rivers and the bridges over them
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The wod-bridges unit.  World of Daggerfall - Biomes and World of
 * Daggerfall carry no licence; nothing of theirs was read but their data:
 * the climate map's white river pixels (lf-wod-biomes.c) and the Bridges
 * placement lists (lf-wod-locations.c).  Everything here is ours,
 * re-derived from that data; see docs/world/wod-terrain.org ("Rivers")
 * and docs/world/wod-locations.org ("Bridges over the rivers").
 *
 * Coordinates are world height samples: x east (map_x * 128 + the
 * pixel's sample), y north ((500 - map_y) * 128 + the pixel's sample, the
 * pixel's rows counted from its south edge), so the samples two pixels
 * share are one point and everything computed from them is seamless.
 */

#include "librefall.h"
#include "world/lf-wod-rivers-private.h"
#include "world/lf-wod-locations-private.h"
#include "world/lf-terrain-rivers-private.h"

#include <math.h>
#include <string.h>

#define MAP_W   (LF_MAP_PIXEL_WIDTH)
#define MAP_H   (LF_MAP_PIXEL_HEIGHT)
#define SPAN    (128)
#define HDIM    (LF_TERRAIN_HEIGHTMAP_DIM)
#define TD_DIM  (LF_TERRAIN_TILE_DATA_DIM)

/* a span is a bridge when it is at least this many times as long as wide */
#define SPAN_RATIO       (4.0)
/* samples either side of a span a river may run and count as running
 * along under it, the length it must run there, and the samples past the
 * span's ends over which a river snapped under it bends back to its course */
#define ALONG_SIDE       (12.0)
#define ALONG_LENGTH     (48.0)
#define ALONG_BLEND      (48.0)
/* |cos| of the angle between a river and a span above which the river
 * runs along it, not across */
#define ALONG_COS        (0.9)
/* a crossing nearer the middle than this, at a right angle within this
 * |cos|, is left as it is */
#define CROSS_NEAR       (1.5)
#define CROSS_SQUARE_COS (0.26)
/* samples of straight channel either side of the deck under a routed
 * crossing */
#define CROSS_STRAIGHT   (3.0)
/* samples between the points a reroute's curves are sampled at */
#define CURVE_STEP       (4.0)
/* samples of channel a river's dead end, extended under a bridge,
 * runs on past it when no other dead end waits there */
#define TAIL             (32.0)
/* the dead ends of a line: bit 0 its first point, bit 1 its last (a
 * source: a pixel of one link; not a mouth, which ends at an edge) */
#define DEAD_FIRST       (1u)
#define DEAD_LAST        (2u)
/* samples a river may run from a sample and still keep the bed under a
 * bridge's levelled corridor (it is never raised over the river) */
#define NOTCH            ((gdouble)LF_TERRAIN_STREAM_HALF_WIDTH + 2.0)
/* metres under a bridge's level its river's bed may keep */
#define NOTCH_DEPTH      (3.0f)

static const gint DX[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };
static const gint DY[8] = { -1, -1, 0, 1, 1, 1, 0, -1 };
static const guint8 BIT[8] = {
	LF_ROAD_DIR_N, LF_ROAD_DIR_NE, LF_ROAD_DIR_E, LF_ROAD_DIR_SE,
	LF_ROAD_DIR_S, LF_ROAD_DIR_SW, LF_ROAD_DIR_W, LF_ROAD_DIR_NW
};

typedef struct {
	gdouble x;
	gdouble y;
} Pt;

typedef struct {
	gdouble x0;
	gdouble y0;
	gdouble x1;
	gdouble y1;
} Seg;

struct _LfWodRivers {
	gint        ref_count;
	GPtrArray  *lines;        /* GArray of Pt each */
	GArray     *segs;         /* Seg, every line's, in order */
	GHashTable *seg_bins;     /* pixel key -> GArray of guint (segment indices) */
	GArray     *bridges;      /* LfWodBridge */
	GHashTable *bridge_bins;  /* pixel key -> GArray of guint (bridge indices) */
};

static guint
pixel_key(
	gint x,
	gint y
){
	return (guint)y * (guint)MAP_W + (guint)x + 1u;
}

/* the middle of map pixel (@px, @py) in world samples */
static Pt
pixel_middle(
	gint px,
	gint py
){
	Pt p;

	p.x = (gdouble)px * SPAN + 64.0;
	p.y = (gdouble)(MAP_H - py) * SPAN + 64.0;
	return p;
}

/* ------------------------------------------------------------------ */
/* the lines                                                          */
/* ------------------------------------------------------------------ */

static guint
bit_count(guint8 m)
{
	guint n;

	n = 0;
	while (m != 0) {
		n += m & 1u;
		m >>= 1;
	}
	return n;
}

static gboolean
links(
	const guint8 *masks,
	gint          x,
	gint          y,
	guint         d
){
	gint nx;
	gint ny;

	nx = x + DX[d];
	ny = y + DY[d];
	if (nx < 0 || nx >= MAP_W || ny < 0 || ny >= MAP_H)
		return FALSE;
	return (masks[(gsize)ny * MAP_W + (gsize)nx] & BIT[(d + 4) % 8]) != 0;
}

/*
 * walk:
 * One line from pixel (@x, @y) out by direction @d: through every pixel
 * of two links, until a pixel of one or three and more links (a source,
 * a mouth, a confluence), the start again (a loop), or a link to no
 * river pixel (towards the sea at a mouth: the line ends at the shared
 * edge or corner, where the painter's line always ended).  @seen keeps
 * the links walked (one bit per direction per pixel).
 */
static GArray *
walk(
	const guint8 *masks,
	guint8       *seen,
	gint          x,
	gint          y,
	guint         d,
	guint8       *dead
){
	GArray *line;
	Pt p;
	gint sx;
	gint sy;

	*dead = bit_count(masks[(gsize)y * MAP_W + x]) == 1 ? DEAD_FIRST : 0;
	line = g_array_new(FALSE, FALSE, sizeof(Pt));
	p = pixel_middle(x, y);
	g_array_append_val(line, p);
	sx = x;
	sy = y;
	seen[(gsize)y * MAP_W + x] |= BIT[d];
	for (;;) {
		guint8 m;
		guint k;
		guint next;

		if (!links(masks, x, y, d)) {
			p = pixel_middle(x, y);
			p.x += (gdouble)DX[d] * 64.0;
			p.y -= (gdouble)DY[d] * 64.0;
			g_array_append_val(line, p);
			break;
		}
		x += DX[d];
		y += DY[d];
		seen[(gsize)y * MAP_W + x] |= BIT[(d + 4) % 8];
		p = pixel_middle(x, y);
		g_array_append_val(line, p);
		m = masks[(gsize)y * MAP_W + x];
		if (bit_count(m) == 1)
			*dead |= DEAD_LAST;
		if (bit_count(m) != 2 || (x == sx && y == sy))
			break;
		/* the other link of a pixel of two */
		next = 8;
		for (k = 0; k < 8; k++)
			if ((m & BIT[k]) != 0 && k != (d + 4) % 8)
				next = k;
		if (next == 8 || (seen[(gsize)y * MAP_W + x] & BIT[next]) != 0)
			break;
		seen[(gsize)y * MAP_W + x] |= BIT[next];
		d = next;
	}
	return line;
}

/*
 * chaikin:
 * One round of corner cutting with both ends kept (a line's ends are
 * sources, mouths and confluences, where other lines meet it): each
 * segment gives its points at a quarter and three quarters.
 */
static GArray *
chaikin(GArray *line)
{
	GArray *out;
	guint i;

	if (line->len < 3)
		return g_array_ref(line);
	out = g_array_sized_new(FALSE, FALSE, sizeof(Pt), line->len * 2);
	g_array_append_val(out, g_array_index(line, Pt, 0));
	for (i = 0; i + 1 < line->len; i++) {
		const Pt *a;
		const Pt *b;
		Pt q;
		Pt r;

		a = &g_array_index(line, Pt, i);
		b = &g_array_index(line, Pt, i + 1);
		q.x = a->x * 0.75 + b->x * 0.25;
		q.y = a->y * 0.75 + b->y * 0.25;
		r.x = a->x * 0.25 + b->x * 0.75;
		r.y = a->y * 0.25 + b->y * 0.75;
		if (i > 0)
			g_array_append_val(out, q);
		if (i + 2 < line->len)
			g_array_append_val(out, r);
	}
	g_array_append_val(out, g_array_index(line, Pt, line->len - 1));
	return out;
}

static GPtrArray *
build_lines(
	const guint8 *masks,
	GArray       *dead
){
	g_autofree guint8 *seen = NULL;
	GPtrArray *lines;
	gint pass;
	gint x;
	gint y;

	lines = g_ptr_array_new_with_free_func((GDestroyNotify)g_array_unref);
	if (masks == NULL)
		return lines;
	seen = g_malloc0((gsize)MAP_W * MAP_H);
	/* first from every end and confluence, then what is left: loops */
	for (pass = 0; pass < 2; pass++) {
		for (y = 0; y < MAP_H; y++) {
			for (x = 0; x < MAP_W; x++) {
				guint8 flags;
				guint8 m;
				guint d;

				m = masks[(gsize)y * MAP_W + x];
				if (m == 0 || (pass == 0 && bit_count(m) == 2))
					continue;
				for (d = 0; d < 8; d++) {
					if ((m & BIT[d]) == 0 || (seen[(gsize)y * MAP_W + x] & BIT[d]) != 0)
						continue;
					g_ptr_array_add(lines, walk(masks, seen, x, y, d, &flags));
					g_array_append_val(dead, flags);
				}
			}
		}
	}
	return lines;
}

/* ------------------------------------------------------------------ */
/* geometry helpers                                                   */
/* ------------------------------------------------------------------ */

static gdouble
segment_distance(
	const Seg *s,
	gdouble    x,
	gdouble    y
){
	gdouble vx;
	gdouble vy;
	gdouble len2;
	gdouble t;
	gdouble dx;
	gdouble dy;

	vx = s->x1 - s->x0;
	vy = s->y1 - s->y0;
	len2 = vx * vx + vy * vy;
	t = len2 > 0.0 ? ((x - s->x0) * vx + (y - s->y0) * vy) / len2 : 0.0;
	t = CLAMP(t, 0.0, 1.0);
	dx = x - (s->x0 + vx * t);
	dy = y - (s->y0 + vy * t);
	return sqrt(dx * dx + dy * dy);
}

/* the cumulative lengths of a line's points */
static gdouble *
arc_lengths(GArray *line)
{
	gdouble *cum;
	guint i;

	cum = g_new(gdouble, MAX(line->len, 1u));
	cum[0] = 0.0;
	for (i = 1; i < line->len; i++) {
		const Pt *a = &g_array_index(line, Pt, i - 1);
		const Pt *b = &g_array_index(line, Pt, i);

		cum[i] = cum[i - 1] + hypot(b->x - a->x, b->y - a->y);
	}
	return cum;
}

/* the point and unit tangent at arc length @s along @line */
static void
point_at(
	GArray        *line,
	const gdouble *cum,
	gdouble        s,
	Pt            *p,
	Pt            *t
){
	guint i;

	for (i = 1; i + 1 < line->len && cum[i] < s; i++)
		;
	{
		const Pt *a = &g_array_index(line, Pt, i - 1);
		const Pt *b = &g_array_index(line, Pt, i);
		gdouble len;
		gdouble f;

		len = cum[i] - cum[i - 1];
		f = len > 0.0 ? CLAMP((s - cum[i - 1]) / len, 0.0, 1.0) : 0.0;
		p->x = a->x + (b->x - a->x) * f;
		p->y = a->y + (b->y - a->y) * f;
		t->x = len > 0.0 ? (b->x - a->x) / len : 1.0;
		t->y = len > 0.0 ? (b->y - a->y) / len : 0.0;
	}
}

/* a cubic Hermite curve from @a (tangent @ta) to @b (tangent @tb), unit
 * tangents scaled by the chord, appended without its first point */
static void
hermite(
	GArray   *out,
	const Pt *a,
	const Pt *ta,
	const Pt *b,
	const Pt *tb
){
	gdouble chord;
	guint n;
	guint i;

	chord = hypot(b->x - a->x, b->y - a->y);
	n = MAX(2u, (guint)ceil(chord / CURVE_STEP));
	for (i = 1; i <= n; i++) {
		gdouble t;
		gdouble h00;
		gdouble h10;
		gdouble h01;
		gdouble h11;
		Pt p;

		t = (gdouble)i / (gdouble)n;
		h00 = 2.0 * t * t * t - 3.0 * t * t + 1.0;
		h10 = t * t * t - 2.0 * t * t + t;
		h01 = -2.0 * t * t * t + 3.0 * t * t;
		h11 = t * t * t - t * t;
		p.x = h00 * a->x + h10 * chord * ta->x + h01 * b->x + h11 * chord * tb->x;
		p.y = h00 * a->y + h10 * chord * ta->y + h01 * b->y + h11 * chord * tb->y;
		g_array_append_val(out, p);
	}
}

/* ------------------------------------------------------------------ */
/* the bridges                                                        */
/* ------------------------------------------------------------------ */

/* a crossing of a bridge's axis by a river segment */
typedef struct {
	guint   line;
	guint   seg;      /* segment index within the line */
	gdouble t;        /* along the segment */
	gdouble s;        /* along the axis, samples from the centre */
	gdouble cosang;   /* |cos| between the river and the span */
} Crossing;

/*
 * bridge_of:
 * The bridge a placement makes, or FALSE: a placement of kind bridge
 * whose span (the measured extent, else the footprint) is at least
 * SPAN_RATIO times as long as it is wide.
 */
static gboolean
bridge_of(
	LfWodLocations       *locations,
	const LfWodPlacement *p,
	guint                 index,
	LfWodBridge          *b
){
	gdouble r;
	gdouble scale;
	gint x0;
	gint y0;
	gint w;
	gint h;

	if (p->kind != LF_WOD_PLACEMENT_BRIDGE)
		return FALSE;
	if (!lf_wod_locations_get_extent(locations, p->prefab, &x0, &y0, &w, &h)) {
		guint n_objects;

		/* unmeasured: the footprint, centred */
		w = h = 0;
		(void)lf_wod_locations_get_prefab(locations, p->prefab, &w, &h, &n_objects);
		x0 = -w / 2;
		y0 = -h / 2;
	}
	if (w <= 0 || h <= 0 || (gdouble)h < SPAN_RATIO * (gdouble)w)
		return FALSE;
	memset(b, 0, sizeof(*b));
	scale = p->scale > 0.0f ? (gdouble)p->scale : 1.0;
	r = (gdouble)p->rotation * G_PI / 180.0;
	b->placement = index;
	b->map_x = p->map_x;
	b->map_y = p->map_y;
	b->cx = (gdouble)p->map_x * SPAN + (gdouble)p->terrain_x;
	b->cy = (gdouble)(MAP_H - p->map_y) * SPAN + (gdouble)p->terrain_y;
	/* Unity's Y turn takes local +Z (north) to (sin, cos) */
	b->ux = sin(r);
	b->uy = cos(r);
	b->a0 = (gdouble)y0 * scale;
	b->a1 = (gdouble)(y0 + h) * scale;
	b->c0 = (gdouble)x0 * scale;
	b->c1 = (gdouble)(x0 + w) * scale;
	b->cross_x = b->cx;
	b->cross_y = b->cy;
	b->kind = LF_WOD_BRIDGE_DRY;
	/* its parts along the span, or the whole span as one */
	b->n_parts = lf_wod_locations_get_span_parts(locations, p->prefab, b->part_a0, b->part_a1, b->part_index,
	                                             LF_WOD_BRIDGE_MAX_PARTS);
	if (b->n_parts == 0) {
		b->n_parts = 1;
		b->part_a0[0] = b->a0;
		b->part_a1[0] = b->a1;
		b->part_index[0] = G_MAXUINT;
	} else {
		guint k;

		for (k = 0; k < b->n_parts; k++) {
			b->part_a0[k] *= scale;
			b->part_a1[k] *= scale;
		}
	}
	return TRUE;
}

/* the along (a) and across (c) coordinates of a world point for a bridge:
 * across grows to the span's right (local +X: (cos, -sin)) */
static void
bridge_local(
	const LfWodBridge *b,
	gdouble            x,
	gdouble            y,
	gdouble           *a,
	gdouble           *c
){
	gdouble dx;
	gdouble dy;

	dx = x - b->cx;
	dy = y - b->cy;
	*a = dx * b->ux + dy * b->uy;
	*c = dx * b->uy - dy * b->ux;
}

gdouble
lf_wod_rivers_corridor_distance(
	const LfWodBridge *bridge,
	guint32            kept,
	gdouble            x,
	gdouble            y
){
	gdouble a;
	gdouble c;
	gdouble dc;
	gdouble best;
	guint k;

	g_return_val_if_fail(bridge != NULL, G_MAXDOUBLE);

	bridge_local(bridge, x, y, &a, &c);
	dc = MAX(MAX(bridge->c0 - c, c - bridge->c1), 0.0);
	best = G_MAXDOUBLE;
	for (k = 0; k < bridge->n_parts; k++) {
		gdouble da;

		if ((kept & (1u << k)) == 0)
			continue;
		da = MAX(MAX(bridge->part_a0[k] - a, a - bridge->part_a1[k]), 0.0);
		best = MIN(best, sqrt(da * da + dc * dc));
	}
	return best;
}

guint32
lf_wod_rivers_all_parts(const LfWodBridge *bridge)
{
	g_return_val_if_fail(bridge != NULL, 0);
	return bridge->n_parts >= 32 ? G_MAXUINT32 : (1u << bridge->n_parts) - 1u;
}

guint32
lf_wod_rivers_bridge_skip(
	const LfWodBridge *bridge,
	guint32            kept
){
	guint32 skip;
	guint k;

	g_return_val_if_fail(bridge != NULL, 0);

	skip = 0;
	for (k = 0; k < bridge->n_parts; k++)
		if ((kept & (1u << k)) == 0 && bridge->part_index[k] < 32)
			skip |= 1u << bridge->part_index[k];
	return skip;
}

/*
 * crossings_of:
 * Every crossing of the bridge's axis line, within @reach samples past
 * its ends, by a river segment that is not near parallel to it
 * (ALONG_COS); and the river length that runs along under the span.
 */
static GArray *
crossings_of(
	GPtrArray         *lines,
	const LfWodBridge *b,
	gdouble            reach,
	gdouble           *along
){
	GArray *out;
	guint li;

	out = g_array_new(FALSE, FALSE, sizeof(Crossing));
	*along = 0.0;
	for (li = 0; li < lines->len; li++) {
		GArray *line;
		guint i;

		line = (GArray *)g_ptr_array_index(lines, li);
		for (i = 0; i + 1 < line->len; i++) {
			const Pt *p = &g_array_index(line, Pt, i);
			const Pt *q = &g_array_index(line, Pt, i + 1);
			gdouble vx;
			gdouble vy;
			gdouble len;
			gdouble cosang;
			gdouble denom;
			gdouble s;
			gdouble t;
			gdouble pa;
			gdouble pc;
			gdouble qa;
			gdouble qc;

			vx = q->x - p->x;
			vy = q->y - p->y;
			len = hypot(vx, vy);
			if (len <= 0.0)
				continue;
			/* quick reject: both ends far to one side of the span's box */
			bridge_local(b, p->x, p->y, &pa, &pc);
			bridge_local(b, q->x, q->y, &qa, &qc);
			if ((pa < b->a0 - reach && qa < b->a0 - reach) || (pa > b->a1 + reach && qa > b->a1 + reach))
				continue;
			cosang = fabs((vx * b->ux + vy * b->uy) / len);
			if (cosang > ALONG_COS) {
				/* along: the part of it within ALONG_SIDE of the axis, on the span */
				if (fabs(pc) <= ALONG_SIDE && fabs(qc) <= ALONG_SIDE) {
					gdouble lo;
					gdouble hi;

					lo = MAX(MIN(pa, qa), b->a0);
					hi = MIN(MAX(pa, qa), b->a1);
					if (hi > lo)
						*along += hi - lo;
				}
				continue;
			}
			/* (centre + s u) = p + t v */
			denom = b->ux * vy - b->uy * vx;
			if (fabs(denom) < 1e-12)
				continue;
			s = ((p->x - b->cx) * vy - (p->y - b->cy) * vx) / denom;
			t = ((p->x - b->cx) * b->uy - (p->y - b->cy) * b->ux) / denom;
			if (t < 0.0 || t > 1.0 || s < b->a0 - reach || s > b->a1 + reach)
				continue;
			{
				Crossing c;

				c.line = li;
				c.seg = i;
				c.t = t;
				c.s = s;
				c.cosang = cosang;
				g_array_append_val(out, c);
			}
		}
	}
	return out;
}

/*
 * reroute:
 * Moves the river of @line so it passes under the bridge's middle,
 * square to its span: from the crossing at arc length @arc, the river
 * leaves its course a window before (at least LF_WOD_RIVERS_REROUTE_MIN,
 * more the farther it is moved), curves (cubic Hermite, tangent to the
 * course) to a straight run of channel under the deck through the
 * middle, and curves back onto its course a window after.  The line's
 * ends (sources, mouths and confluences) never move.
 */
static void
reroute(
	GPtrArray   *lines,
	guint        li,
	gdouble      arc,
	LfWodBridge *b
){
	g_autofree gdouble *cum = NULL;
	GArray *line;
	GArray *out;
	Pt p;
	Pt t;
	Pt n;
	Pt a;
	Pt ta;
	Pt z;
	Pt tz;
	Pt e1;
	Pt e2;
	gdouble total;
	gdouble half;
	gdouble window;
	gdouble sa;
	gdouble sz;
	guint i;

	line = (GArray *)g_ptr_array_index(lines, li);
	cum = arc_lengths(line);
	total = cum[line->len - 1];
	point_at(line, cum, arc, &p, &t);
	/* across the span, the way the river flows */
	n.x = b->uy;
	n.y = -b->ux;
	if (n.x * t.x + n.y * t.y < 0.0) {
		n.x = -n.x;
		n.y = -n.y;
	}
	b->moved = hypot(b->cx - p.x, b->cy - p.y);
	window = MAX((gdouble)LF_WOD_RIVERS_REROUTE_MIN, 2.0 * b->moved + 32.0);
	sa = MAX(0.0, arc - window);
	sz = MIN(total, arc + window);
	point_at(line, cum, sa, &a, &ta);
	point_at(line, cum, sz, &z, &tz);
	/* the straight run: the deck's width and a little either side */
	half = MAX(fabs(b->c0), fabs(b->c1)) + CROSS_STRAIGHT;
	e1.x = b->cx - n.x * half;
	e1.y = b->cy - n.y * half;
	e2.x = b->cx + n.x * half;
	e2.y = b->cy + n.y * half;

	out = g_array_sized_new(FALSE, FALSE, sizeof(Pt), line->len + 64);
	for (i = 0; i < line->len && cum[i] < sa; i++)
		g_array_append_val(out, g_array_index(line, Pt, i));
	g_array_append_val(out, a);
	hermite(out, &a, &ta, &e1, &n);
	g_array_append_val(out, e2);
	hermite(out, &e2, &n, &z, &tz);
	for (; i < line->len; i++)
		if (cum[i] > sz)
			g_array_append_val(out, g_array_index(line, Pt, i));
	g_ptr_array_index(lines, li) = out;
	g_array_unref(line);
	b->rerouted = TRUE;
}

/*
 * snap_along:
 * A river running along under a span within ALONG_SIDE of its axis is
 * laid under it: every point of a near parallel stretch (not a line's
 * end, where other lines meet it) is moved onto the axis over the span,
 * and back to its course over ALONG_BLEND samples past either end.
 */
static void
snap_along(
	GPtrArray         *lines,
	const LfWodBridge *b
){
	guint li;

	for (li = 0; li < lines->len; li++) {
		GArray *line;
		guint i;

		line = (GArray *)g_ptr_array_index(lines, li);
		for (i = 1; i + 1 < line->len; i++) {
			Pt *p = &g_array_index(line, Pt, i);
			const Pt *prev = &g_array_index(line, Pt, i - 1);
			const Pt *next = &g_array_index(line, Pt, i + 1);
			gdouble a;
			gdouble c;
			gdouble vx;
			gdouble vy;
			gdouble len;
			gdouble f;

			bridge_local(b, p->x, p->y, &a, &c);
			if (fabs(c) > ALONG_SIDE || a < b->a0 - ALONG_BLEND || a > b->a1 + ALONG_BLEND)
				continue;
			vx = next->x - prev->x;
			vy = next->y - prev->y;
			len = hypot(vx, vy);
			if (len <= 0.0 || fabs((vx * b->ux + vy * b->uy) / len) <= ALONG_COS)
				continue;
			/* 1 over the span, easing to 0 over the blend past its ends */
			if (a < b->a0)
				f = 1.0 - (b->a0 - a) / ALONG_BLEND;
			else if (a > b->a1)
				f = 1.0 - (a - b->a1) / ALONG_BLEND;
			else
				f = 1.0;
			f = f * f * (3.0 - 2.0 * f);
			/* across is (uy, -ux): take the across part away */
			p->x -= f * c * b->uy;
			p->y += f * c * b->ux;
		}
	}
}

/*
 * extend_dead_end:
 * A bridge no river crosses or runs along may stand where the climate
 * map leaves a gap: a river that ends (a source, not a mouth) within
 * LF_WOD_RIVERS_BRIDGE_REACH of its middle, heading for it.  The river
 * is carried on under the middle, square to the span, to the dead end
 * of another river waiting on the far side (the gap closed), or
 * TAIL samples past the deck.  A new line; the old ends stay where
 * they were (and are dead ends no longer).  FALSE when there is none.
 */
static gboolean
extend_dead_end(
	GPtrArray   *lines,
	GArray      *dead,
	LfWodBridge *b
){
	GArray *out;
	Pt e;
	Pt te;
	Pt n;
	Pt e1;
	Pt e2;
	Pt f;
	Pt tf;
	gdouble best;
	gdouble half;
	guint best_line;
	guint best_end;
	guint li;
	guint end;
	gboolean other;
	guint other_line;
	guint other_end;

	best = (gdouble)LF_WOD_RIVERS_BRIDGE_REACH;
	best_line = G_MAXUINT;
	best_end = 0;
	for (li = 0; li < lines->len; li++) {
		GArray *line = (GArray *)g_ptr_array_index(lines, li);

		for (end = 0; end < 2; end++) {
			const Pt *q;
			const Pt *r;
			gdouble d;
			gdouble tx;
			gdouble ty;
			gdouble tl;

			if ((g_array_index(dead, guint8, li) & (end == 0 ? DEAD_FIRST : DEAD_LAST)) == 0 || line->len < 2)
				continue;
			q = &g_array_index(line, Pt, end == 0 ? 0 : line->len - 1);
			r = &g_array_index(line, Pt, end == 0 ? 1 : line->len - 2);
			d = hypot(b->cx - q->x, b->cy - q->y);
			tx = q->x - r->x;
			ty = q->y - r->y;
			tl = hypot(tx, ty);
			/* heading for the bridge */
			if (d >= best || tl <= 0.0 || d <= 0.0 || (tx * (b->cx - q->x) + ty * (b->cy - q->y)) / (tl * d) < 0.3)
				continue;
			best = d;
			best_line = li;
			best_end = end;
		}
	}
	if (best_line == G_MAXUINT)
		return FALSE;
	{
		GArray *line = (GArray *)g_ptr_array_index(lines, best_line);
		const Pt *q = &g_array_index(line, Pt, best_end == 0 ? 0 : line->len - 1);
		const Pt *r = &g_array_index(line, Pt, best_end == 0 ? 1 : line->len - 2);
		gdouble tl;

		e = *q;
		tl = hypot(q->x - r->x, q->y - r->y);
		te.x = (q->x - r->x) / tl;
		te.y = (q->y - r->y) / tl;
	}
	/* across the span, from the dead end's side to the far side */
	n.x = b->uy;
	n.y = -b->ux;
	if (n.x * (b->cx - e.x) + n.y * (b->cy - e.y) < 0.0) {
		n.x = -n.x;
		n.y = -n.y;
	}
	half = MAX(fabs(b->c0), fabs(b->c1)) + CROSS_STRAIGHT;
	e1.x = b->cx - n.x * half;
	e1.y = b->cy - n.y * half;
	e2.x = b->cx + n.x * half;
	e2.y = b->cy + n.y * half;

	/* another dead end on the far side, heading back for the bridge */
	other = FALSE;
	other_line = 0;
	other_end = 0;
	best = (gdouble)LF_WOD_RIVERS_BRIDGE_REACH;
	for (li = 0; li < lines->len; li++) {
		GArray *line = (GArray *)g_ptr_array_index(lines, li);

		for (end = 0; end < 2; end++) {
			const Pt *q;
			const Pt *r;
			gdouble d;
			gdouble tx;
			gdouble ty;
			gdouble tl;

			if ((li == best_line && end == best_end) || line->len < 2 ||
			    (g_array_index(dead, guint8, li) & (end == 0 ? DEAD_FIRST : DEAD_LAST)) == 0)
				continue;
			q = &g_array_index(line, Pt, end == 0 ? 0 : line->len - 1);
			r = &g_array_index(line, Pt, end == 0 ? 1 : line->len - 2);
			d = hypot(b->cx - q->x, b->cy - q->y);
			tx = q->x - r->x;
			ty = q->y - r->y;
			tl = hypot(tx, ty);
			if (d >= best || tl <= 0.0 || d <= 0.0 || n.x * (q->x - b->cx) + n.y * (q->y - b->cy) <= half ||
			    (tx * (b->cx - q->x) + ty * (b->cy - q->y)) / (tl * d) < 0.3)
				continue;
			best = d;
			other = TRUE;
			other_line = li;
			other_end = end;
			f = *q;
			/* the river leaves that end into its line */
			tf.x = -tx / tl;
			tf.y = -ty / tl;
		}
	}

	out = g_array_new(FALSE, FALSE, sizeof(Pt));
	g_array_append_val(out, e);
	hermite(out, &e, &te, &e1, &n);
	g_array_append_val(out, e2);
	if (other) {
		hermite(out, &e2, &n, &f, &tf);
		g_array_index(dead, guint8, other_line) &= (guint8)~(other_end == 0 ? DEAD_FIRST : DEAD_LAST);
	} else {
		Pt t;

		t.x = e2.x + n.x * TAIL;
		t.y = e2.y + n.y * TAIL;
		g_array_append_val(out, t);
	}
	g_array_index(dead, guint8, best_line) &= (guint8)~(best_end == 0 ? DEAD_FIRST : DEAD_LAST);
	g_ptr_array_add(lines, out);
	{
		guint8 flags = other ? 0 : DEAD_LAST;

		g_array_append_val(dead, flags);
	}
	b->moved = hypot(b->cx - e.x, b->cy - e.y);
	return TRUE;
}

/*
 * route_bridge:
 * Classifies a bridge and routes its river:
 * - along: a river runs ALONG_LENGTH samples or more along the span
 *   within ALONG_SIDE of its axis: laid under it (snap_along());
 * - crossing: a river crosses the span; the crossing nearest the middle
 *   is moved to pass under the middle, square to the span (left when it
 *   already does);
 * - implied: no river crosses the span, but one crosses its axis within
 *   LF_WOD_RIVERS_BRIDGE_REACH past its ends, or a river ends heading
 *   for it within that reach (extend_dead_end()): routed under the
 *   middle;
 * - dry: none of these.
 */
static void
route_bridge(
	GPtrArray   *lines,
	GArray      *dead,
	LfWodBridge *b
){
	g_autoptr(GArray) found = NULL;
	const Crossing *best;
	gdouble along;
	guint i;

	found = crossings_of(lines, b, (gdouble)LF_WOD_RIVERS_BRIDGE_REACH, &along);
	if (along >= ALONG_LENGTH) {
		b->kind = LF_WOD_BRIDGE_ALONG;
		snap_along(lines, b);
		b->rerouted = TRUE;
		return;
	}
	best = NULL;
	for (i = 0; i < found->len; i++) {
		const Crossing *c = &g_array_index(found, Crossing, i);

		if (best == NULL || fabs(c->s) < fabs(best->s) ||
		    (fabs(c->s) == fabs(best->s) && c->line < best->line))
			best = c;
	}
	if (best == NULL) {
		if (extend_dead_end(lines, dead, b)) {
			b->kind = LF_WOD_BRIDGE_IMPLIED;
			b->rerouted = TRUE;
		}
		return;
	}
	b->kind = best->s >= b->a0 && best->s <= b->a1 ? LF_WOD_BRIDGE_CROSSING : LF_WOD_BRIDGE_IMPLIED;
	b->cross_x = b->cx + best->s * b->ux;
	b->cross_y = b->cy + best->s * b->uy;
	if (b->kind == LF_WOD_BRIDGE_CROSSING && fabs(best->s) <= CROSS_NEAR && best->cosang <= CROSS_SQUARE_COS)
		return;
	{
		g_autofree gdouble *cum = NULL;
		GArray *line;

		line = (GArray *)g_ptr_array_index(lines, best->line);
		cum = arc_lengths(line);
		reroute(lines, best->line, cum[best->seg] + best->t * (cum[best->seg + 1] - cum[best->seg]), b);
	}
	b->cross_x = b->cx;
	b->cross_y = b->cy;
}

/* ------------------------------------------------------------------ */
/* bins                                                               */
/* ------------------------------------------------------------------ */

static void
bin_add(
	GHashTable *bins,
	gdouble     x0,
	gdouble     y0,
	gdouble     x1,
	gdouble     y1,
	guint       value
){
	gint px0;
	gint px1;
	gint py0;
	gint py1;
	gint px;
	gint py;

	/* pixel px holds x in [px * 128, px * 128 + 128]; pixel py holds y in
	 * [(500 - py) * 128, (500 - py) * 128 + 128] */
	px0 = MAX((gint)floor((MIN(x0, x1) - LF_WOD_RIVERS_BIN_MARGIN) / SPAN), 0);
	px1 = MIN((gint)floor((MAX(x0, x1) + LF_WOD_RIVERS_BIN_MARGIN) / SPAN), MAP_W - 1);
	py0 = MAX(MAP_H - (gint)floor((MAX(y0, y1) + LF_WOD_RIVERS_BIN_MARGIN) / SPAN), 0);
	py1 = MIN(MAP_H - (gint)floor((MIN(y0, y1) - LF_WOD_RIVERS_BIN_MARGIN) / SPAN), MAP_H - 1);
	for (py = py0; py <= py1; py++) {
		for (px = px0; px <= px1; px++) {
			GArray *bin;
			gpointer key;

			key = GUINT_TO_POINTER(pixel_key(px, py));
			bin = (GArray *)g_hash_table_lookup(bins, key);
			if (bin == NULL) {
				bin = g_array_new(FALSE, FALSE, sizeof(guint));
				g_hash_table_insert(bins, key, bin);
			}
			g_array_append_val(bin, value);
		}
	}
}

static GArray *
bin_of(
	GHashTable *bins,
	gint        map_x,
	gint        map_y
){
	if (map_x < 0 || map_x >= MAP_W || map_y < 0 || map_y >= MAP_H)
		return NULL;
	return (GArray *)g_hash_table_lookup(bins, GUINT_TO_POINTER(pixel_key(map_x, map_y)));
}

/* ------------------------------------------------------------------ */
/* the object                                                         */
/* ------------------------------------------------------------------ */

LfWodRivers *
lf_wod_rivers_new(
	const guint8   *masks,
	LfWodLocations *locations
){
	g_autoptr(GArray) dead = NULL;
	LfWodRivers *self;
	gint64 start;
	guint counts[LF_WOD_BRIDGE_KIND_COUNT];
	guint rerouted;
	guint i;
	guint k;

	g_return_val_if_fail(locations == NULL || LF_IS_WOD_LOCATIONS(locations), NULL);

	start = g_get_monotonic_time();
	self = g_new0(LfWodRivers, 1);
	self->ref_count = 1;
	self->bridges = g_array_new(FALSE, FALSE, sizeof(LfWodBridge));
	self->seg_bins = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL,
	                                       (GDestroyNotify)g_array_unref);
	self->bridge_bins = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL,
	                                          (GDestroyNotify)g_array_unref);

	/* the white pixels' lines, smoothed */
	dead = g_array_new(FALSE, FALSE, sizeof(guint8));
	self->lines = build_lines(masks, dead);
	for (k = 0; k < LF_WOD_RIVERS_SMOOTHING; k++) {
		for (i = 0; i < self->lines->len; i++) {
			GArray *line;

			line = chaikin((GArray *)g_ptr_array_index(self->lines, i));
			g_array_unref((GArray *)g_ptr_array_index(self->lines, i));
			g_ptr_array_index(self->lines, i) = line;
		}
	}

	/* the bridges, in the placements' order, each routing its river */
	if (locations != NULL) {
		const LfWodPlacement *all;
		guint n_all;

		all = lf_wod_locations_get_all_placements(locations, &n_all);
		for (i = 0; all != NULL && i < n_all; i++) {
			LfWodBridge b;

			if (!bridge_of(locations, &all[i], i, &b))
				continue;
			route_bridge(self->lines, dead, &b);
			g_array_append_val(self->bridges, b);
		}
	}

	/* the segments, binned by the pixels they reach */
	self->segs = g_array_new(FALSE, FALSE, sizeof(Seg));
	for (i = 0; i < self->lines->len; i++) {
		GArray *line;
		guint j;

		line = (GArray *)g_ptr_array_index(self->lines, i);
		for (j = 0; j + 1 < line->len; j++) {
			Seg s;

			s.x0 = g_array_index(line, Pt, j).x;
			s.y0 = g_array_index(line, Pt, j).y;
			s.x1 = g_array_index(line, Pt, j + 1).x;
			s.y1 = g_array_index(line, Pt, j + 1).y;
			if (s.x0 == s.x1 && s.y0 == s.y1)
				continue;
			bin_add(self->seg_bins, s.x0, s.y0, s.x1, s.y1, self->segs->len);
			g_array_append_val(self->segs, s);
		}
	}
	memset(counts, 0, sizeof(counts));
	rerouted = 0;
	for (i = 0; i < self->bridges->len; i++) {
		const LfWodBridge *b = &g_array_index(self->bridges, LfWodBridge, i);
		gdouble corners[4][2];
		gdouble x0;
		gdouble x1;
		gdouble y0;
		gdouble y1;
		guint c;

		counts[b->kind]++;
		if (b->rerouted)
			rerouted++;
		/* the corridor's corners, its band and the relief's fade around */
		for (c = 0; c < 4; c++) {
			gdouble a = (c & 1) ? b->a1 : b->a0;
			gdouble w = (c & 2) ? b->c1 : b->c0;

			corners[c][0] = b->cx + a * b->ux + w * b->uy;
			corners[c][1] = b->cy + a * b->uy - w * b->ux;
		}
		x0 = MIN(MIN(corners[0][0], corners[1][0]), MIN(corners[2][0], corners[3][0]));
		x1 = MAX(MAX(corners[0][0], corners[1][0]), MAX(corners[2][0], corners[3][0]));
		y0 = MIN(MIN(corners[0][1], corners[1][1]), MIN(corners[2][1], corners[3][1]));
		y1 = MAX(MAX(corners[0][1], corners[1][1]), MAX(corners[2][1], corners[3][1]));
		bin_add(self->bridge_bins, x0, y0, x1, y1, i);
	}
	if (self->lines->len > 0 || self->bridges->len > 0)
		g_message("wod-rivers: %u river line(s), %u segment(s); %u bridge(s): %u crossing, %u along, "
		          "%u implied, %u dry; %u river(s) routed under their bridge; %.1f ms",
		          self->lines->len, self->segs->len, self->bridges->len,
		          counts[LF_WOD_BRIDGE_CROSSING], counts[LF_WOD_BRIDGE_ALONG],
		          counts[LF_WOD_BRIDGE_IMPLIED], counts[LF_WOD_BRIDGE_DRY], rerouted,
		          (gdouble)(g_get_monotonic_time() - start) / 1000.0);
	return self;
}

LfWodRivers *
lf_wod_rivers_ref(LfWodRivers *self)
{
	g_return_val_if_fail(self != NULL, NULL);

	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_wod_rivers_unref(LfWodRivers *self)
{
	g_return_if_fail(self != NULL);

	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_ptr_array_unref(self->lines);
	g_array_unref(self->segs);
	g_hash_table_unref(self->seg_bins);
	g_array_unref(self->bridges);
	g_hash_table_unref(self->bridge_bins);
	g_free(self);
}

guint
lf_wod_rivers_get_line_count(LfWodRivers *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->lines->len;
}

guint
lf_wod_rivers_get_segment_count(LfWodRivers *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->segs->len;
}

guint
lf_wod_rivers_get_bridge_count(LfWodRivers *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->bridges->len;
}

const LfWodBridge *
lf_wod_rivers_get_bridge(
	LfWodRivers *self,
	guint        index
){
	g_return_val_if_fail(self != NULL, NULL);

	if (index >= self->bridges->len)
		return NULL;
	return &g_array_index(self->bridges, LfWodBridge, index);
}

const LfWodBridge *
lf_wod_rivers_find_bridge(
	LfWodRivers *self,
	guint        placement
){
	guint i;

	g_return_val_if_fail(self != NULL, NULL);

	for (i = 0; i < self->bridges->len; i++)
		if (g_array_index(self->bridges, LfWodBridge, i).placement == placement)
			return &g_array_index(self->bridges, LfWodBridge, i);
	return NULL;
}

/* the world point's map pixel (a point on an edge belongs to either: the
 * bins reach LF_WOD_RIVERS_BIN_MARGIN past every edge) */
static void
pixel_of(
	gdouble  x,
	gdouble  y,
	gint    *px,
	gint    *py
){
	*px = CLAMP((gint)floor(x / SPAN), 0, MAP_W - 1);
	*py = CLAMP(MAP_H - (gint)floor(y / SPAN), 0, MAP_H - 1);
}

guint32
lf_wod_rivers_bridge_kept(
	const LfWodBridge *bridge,
	LfWodTownFunc      town,
	gpointer           user_data
){
	guint32 kept;
	guint k;

	g_return_val_if_fail(bridge != NULL, 0);

	kept = lf_wod_rivers_all_parts(bridge);
	if (town == NULL)
		return kept;
	/* every part whose corridor, a sample around, meets a town's
	 * rectangle in whichever pixel it lies is left out: the span would
	 * run into the town's ground, which is never shaped */
	for (k = 0; k < bridge->n_parts; k++) {
		gdouble a;
		gboolean hit;

		hit = FALSE;
		for (a = bridge->part_a0[k] - 1.0; a <= bridge->part_a1[k] + 1.0 && !hit; a += 1.0) {
			gdouble c;

			for (c = bridge->c0 - 1.0; c <= bridge->c1 + 1.0 && !hit; c += 1.0) {
				LfTerrainRect rect;
				gdouble x;
				gdouble y;
				gdouble lx;
				gdouble ly;
				gint px;
				gint py;

				x = bridge->cx + a * bridge->ux + c * bridge->uy;
				y = bridge->cy + a * bridge->uy - c * bridge->ux;
				pixel_of(x, y, &px, &py);
				if (!town(user_data, px, py, &rect) || rect.x_max <= rect.x_min)
					continue;
				lx = x - (gdouble)px * SPAN;
				ly = y - (gdouble)(MAP_H - py) * SPAN;
				hit = lx >= (gdouble)rect.x_min && lx <= (gdouble)rect.x_max &&
				      ly >= (gdouble)rect.y_min && ly <= (gdouble)rect.y_max;
			}
		}
		if (hit)
			kept &= ~(1u << k);
	}
	return kept;
}

gdouble
lf_wod_rivers_distance(
	LfWodRivers *self,
	gdouble      x,
	gdouble      y
){
	GArray *bin;
	gdouble best;
	gint px;
	gint py;
	guint i;

	g_return_val_if_fail(self != NULL, G_MAXDOUBLE);

	pixel_of(x, y, &px, &py);
	bin = bin_of(self->seg_bins, px, py);
	best = G_MAXDOUBLE;
	for (i = 0; bin != NULL && i < bin->len; i++)
		best = MIN(best, segment_distance(&g_array_index(self->segs, Seg, g_array_index(bin, guint, i)), x, y));
	return best;
}

guint
lf_wod_rivers_collect_segments(
	LfWodRivers *self,
	gint         map_x,
	gint         map_y,
	gdouble      margin,
	gdouble     *out,
	guint        max
){
	GArray *bin;
	gdouble x0;
	gdouble y0;
	guint n;
	guint i;

	g_return_val_if_fail(self != NULL, 0);
	g_return_val_if_fail(out != NULL || max == 0, 0);

	bin = bin_of(self->seg_bins, map_x, map_y);
	if (bin == NULL)
		return 0;
	margin = MIN(margin, (gdouble)LF_WOD_RIVERS_BIN_MARGIN);
	x0 = (gdouble)map_x * SPAN;
	y0 = (gdouble)(MAP_H - map_y) * SPAN;
	n = 0;
	for (i = 0; i < bin->len && n < max; i++) {
		const Seg *s = &g_array_index(self->segs, Seg, g_array_index(bin, guint, i));

		if (MAX(s->x0, s->x1) < x0 - margin || MIN(s->x0, s->x1) > x0 + SPAN + margin ||
		    MAX(s->y0, s->y1) < y0 - margin || MIN(s->y0, s->y1) > y0 + SPAN + margin)
			continue;
		out[n * 4 + 0] = s->x0;
		out[n * 4 + 1] = s->y0;
		out[n * 4 + 2] = s->x1;
		out[n * 4 + 3] = s->y1;
		n++;
	}
	return n;
}

guint
lf_wod_rivers_collect_bridges(
	LfWodRivers        *self,
	gint                map_x,
	gint                map_y,
	const LfWodBridge **out,
	guint               max
){
	GArray *bin;
	guint n;
	guint i;

	g_return_val_if_fail(self != NULL, 0);
	g_return_val_if_fail(out != NULL || max == 0, 0);

	bin = bin_of(self->bridge_bins, map_x, map_y);
	n = 0;
	for (i = 0; bin != NULL && i < bin->len && n < max; i++)
		out[n++] = &g_array_index(self->bridges, LfWodBridge, g_array_index(bin, guint, i));
	return n;
}

/*
 * distance_field:
 * The distance (samples) of every corner of map pixel (@map_x, @map_y)
 * to the nearest river line, up to @reach (beyond: G_MAXFLOAT); each
 * segment visits only the corners of its box grown by @reach.  NULL when
 * no segment comes within @reach.
 */
static gfloat *
distance_field(
	LfWodRivers *self,
	gint         map_x,
	gint         map_y,
	gdouble      reach
){
	GArray *bin;
	gfloat *field;
	gdouble ox;
	gdouble oy;
	gboolean any;
	guint i;
	gsize k;

	bin = bin_of(self->seg_bins, map_x, map_y);
	if (bin == NULL)
		return NULL;
	ox = (gdouble)map_x * SPAN;
	oy = (gdouble)(MAP_H - map_y) * SPAN;
	field = g_new(gfloat, (gsize)TD_DIM * TD_DIM);
	for (k = 0; k < (gsize)TD_DIM * TD_DIM; k++)
		field[k] = G_MAXFLOAT;
	any = FALSE;
	for (i = 0; i < bin->len; i++) {
		const Seg *s = &g_array_index(self->segs, Seg, g_array_index(bin, guint, i));
		gint x0;
		gint x1;
		gint y0;
		gint y1;
		gint x;
		gint y;

		x0 = MAX((gint)floor(MIN(s->x0, s->x1) - ox - reach), 0);
		x1 = MIN((gint)ceil(MAX(s->x0, s->x1) - ox + reach), TD_DIM - 1);
		y0 = MAX((gint)floor(MIN(s->y0, s->y1) - oy - reach), 0);
		y1 = MIN((gint)ceil(MAX(s->y0, s->y1) - oy + reach), TD_DIM - 1);
		for (y = y0; y <= y1; y++) {
			for (x = x0; x <= x1; x++) {
				gdouble d;

				d = segment_distance(s, ox + (gdouble)x, oy + (gdouble)y);
				if (d <= reach && (gfloat)d < field[(gsize)y * TD_DIM + x]) {
					field[(gsize)y * TD_DIM + x] = (gfloat)d;
					any = TRUE;
				}
			}
		}
	}
	if (!any)
		g_clear_pointer(&field, g_free);
	return field;
}

guint
lf_wod_rivers_paint(
	LfWodRivers *self,
	gint         map_x,
	gint         map_y,
	guint8      *tile_data,
	gfloat      *heights,
	gfloat       dip,
	gboolean     has_rect,
	gfloat       rect_x_min,
	gfloat       rect_x_max,
	gfloat       rect_y_min,
	gfloat       rect_y_max
){
	g_autofree gfloat *field = NULL;
	gfloat reach;
	guint painted;
	gint x;
	gint y;

	g_return_val_if_fail(self != NULL, 0);
	g_return_val_if_fail(tile_data != NULL, 0);

	/* the streams' painter's rule over the network's lines */
	reach = LF_TERRAIN_STREAM_HALF_WIDTH + 1.0f;
	field = distance_field(self, map_x, map_y, (gdouble)reach);
	if (field == NULL)
		return 0;
	painted = 0;
	for (y = 0; y < TD_DIM; y++) {
		for (x = 0; x < TD_DIM; x++) {
			gfloat nearest;

			nearest = field[(gsize)y * TD_DIM + x];
			if (nearest > reach)
				continue;
			/* a town's ground stays its own */
			if (has_rect && (gfloat)x >= rect_x_min && (gfloat)x <= rect_x_max &&
			    (gfloat)y >= rect_y_min && (gfloat)y <= rect_y_max)
				continue;
			/* the bed: lowered under the water and its bank */
			if (heights != NULL && x < HDIM && y < HDIM)
				heights[(gsize)y * HDIM + x] -= dip * (1.0f - nearest / reach);
			if (nearest <= LF_TERRAIN_STREAM_HALF_WIDTH &&
			    tile_data[(gsize)y * TD_DIM + x] != LF_TERRAIN_TILE_WATER) {
				tile_data[(gsize)y * TD_DIM + x] = LF_TERRAIN_TILE_WATER;
				painted++;
			}
		}
	}
	return painted;
}

/* the height at a fractional sample of a pixel's heights (bilinear) */
static gfloat
height_at(
	const gfloat *heights,
	gdouble       x,
	gdouble       y
){
	gint ix;
	gint iy;
	gdouble fx;
	gdouble fy;
	gdouble h;

	x = CLAMP(x, 0.0, (gdouble)(HDIM - 1));
	y = CLAMP(y, 0.0, (gdouble)(HDIM - 1));
	ix = MIN((gint)floor(x), HDIM - 2);
	iy = MIN((gint)floor(y), HDIM - 2);
	fx = x - (gdouble)ix;
	fy = y - (gdouble)iy;
	h = ((gdouble)heights[(gsize)iy * HDIM + ix] * (1.0 - fx) + (gdouble)heights[(gsize)iy * HDIM + ix + 1] * fx) *
	    (1.0 - fy) +
	    ((gdouble)heights[(gsize)(iy + 1) * HDIM + ix] * (1.0 - fx) +
	     (gdouble)heights[(gsize)(iy + 1) * HDIM + ix + 1] * fx) * fy;
	return (gfloat)h;
}

static gint
float_compare(
	gconstpointer a,
	gconstpointer b
){
	gfloat fa = *(const gfloat *)a;
	gfloat fb = *(const gfloat *)b;

	return fa < fb ? -1 : fa > fb ? 1 : 0;
}

gfloat
lf_wod_rivers_bridge_level(
	const LfWodBridge *bridge,
	guint32            kept,
	const gfloat      *heights
){
	g_autoptr(GArray) found = NULL;
	gdouble ox;
	gdouble oy;
	gdouble a;

	g_return_val_if_fail(bridge != NULL, 0.0f);
	g_return_val_if_fail(heights != NULL, 0.0f);

	/* the median along the span inside its own pixel: as much ground
	 * cut as filled where the ground slopes evenly */
	ox = (gdouble)bridge->map_x * SPAN;
	oy = (gdouble)(MAP_H - bridge->map_y) * SPAN;
	found = g_array_new(FALSE, FALSE, sizeof(gfloat));
	for (a = ceil(bridge->a0); a <= bridge->a1; a += 1.0) {
		gdouble x;
		gdouble y;
		gfloat h;

		x = bridge->cx + a * bridge->ux - ox;
		y = bridge->cy + a * bridge->uy - oy;
		if (x < 0.0 || x > (gdouble)(HDIM - 1) || y < 0.0 || y > (gdouble)(HDIM - 1))
			continue;
		if (lf_wod_rivers_corridor_distance(bridge, kept, bridge->cx + a * bridge->ux,
		                                    bridge->cy + a * bridge->uy) > 0.0)
			continue;
		h = height_at(heights, x, y);
		g_array_append_val(found, h);
	}
	if (found->len == 0)
		return height_at(heights, bridge->cx - ox, bridge->cy - oy);
	g_array_sort(found, float_compare);
	return g_array_index(found, gfloat, found->len / 2);
}

guint
lf_wod_rivers_shape_bridges(
	LfWodRivers          *self,
	gint                  map_x,
	gint                  map_y,
	gfloat               *heights,
	gfloat               *classic,
	const LfTerrainRect  *rect,
	LfWodBridgePlanFunc   plan,
	gpointer              user_data,
	LfTerrainSample      *sample,
	LfWodLocations       *locations
){
	const LfWodBridge *near[64];
	LfWodBridgePlan plans[64];
	gboolean planned[64];
	g_autofree gfloat *field = NULL;
	g_autofree gfloat *lowest = NULL;
	gfloat notch_depth;
	gdouble ox;
	gdouble oy;
	gsize k;
	guint n;
	guint changed;
	guint i;
	gint x;
	gint y;

	g_return_val_if_fail(self != NULL, 0);
	g_return_val_if_fail(heights != NULL, 0);
	g_return_val_if_fail(plan != NULL, 0);

	n = lf_wod_rivers_collect_bridges(self, map_x, map_y, near, G_N_ELEMENTS(near));
	if (n == 0)
		return 0;
	notch_depth = NOTCH_DEPTH / (LF_TERRAIN_MAX_HEIGHT * (sample != NULL ? lf_terrain_sample_get_terrain_scale(sample) :
	                                                     LF_TERRAIN_DEFAULT_SCALE));
	ox = (gdouble)map_x * SPAN;
	oy = (gdouble)(MAP_H - map_y) * SPAN;

	/* each bridge's plan; this pixel's own recorded for the scene */
	for (i = 0; i < n; i++) {
		const LfWodBridge *b = near[i];

		planned[i] = plan(user_data, b, &plans[i]);
		if (!planned[i] || sample == NULL || locations == NULL || b->map_x != map_x || b->map_y != map_y)
			continue;
		{
			const LfWodPlacement *all;
			guint n_all;

			all = lf_wod_locations_get_all_placements(locations, &n_all);
			if (all != NULL && b->placement < n_all)
				lf_terrain_sample_add_bridge(sample, all[b->placement].terrain_x, all[b->placement].terrain_y,
				                             plans[i].level, lf_wod_rivers_bridge_skip(b, plans[i].kept));
		}
	}

	/* the lowest level of the corridors over each sample: where two
	 * bridges meet, neither's foot is buried under the other */
	lowest = g_new(gfloat, (gsize)HDIM * HDIM);
	for (k = 0; k < (gsize)HDIM * HDIM; k++)
		lowest[k] = NAN;
	for (i = 0; i < n; i++) {
		if (!planned[i])
			continue;
		for (y = 0; y < HDIM; y++) {
			for (x = 0; x < HDIM; x++) {
				k = (gsize)y * HDIM + x;
				if (lf_wod_rivers_corridor_distance(near[i], plans[i].kept, ox + (gdouble)x, oy + (gdouble)y) > 0.0)
					continue;
				if (isnan(lowest[k]) || plans[i].level < lowest[k])
					lowest[k] = plans[i].level;
			}
		}
	}
	field = distance_field(self, map_x, map_y, NOTCH);

	changed = 0;
	for (i = 0; i < n; i++) {
		const LfWodBridge *b = near[i];
		gboolean any;
		gfloat lv;

		if (!planned[i])
			continue;
		lv = plans[i].level;
		any = FALSE;
		for (y = 0; y < HDIM; y++) {
			for (x = 0; x < HDIM; x++) {
				gdouble d;
				gfloat w;
				gfloat target;
				gboolean river;

				if (rect != NULL && rect->x_max > rect->x_min && (gfloat)x >= rect->x_min &&
				    (gfloat)x <= rect->x_max && (gfloat)y >= rect->y_min && (gfloat)y <= rect->y_max)
					continue;
				d = lf_wod_rivers_corridor_distance(b, plans[i].kept, ox + (gdouble)x, oy + (gdouble)y);
				if (d >= (gdouble)LF_WOD_RIVERS_BRIDGE_BAND)
					continue;
				/* the corridor takes the level, the band blends back */
				w = 1.0f - (gfloat)(d / (gdouble)LF_WOD_RIVERS_BRIDGE_BAND);
				w = w * w * (3.0f - 2.0f * w);
				k = (gsize)y * HDIM + x;
				river = field != NULL && field[(gsize)y * TD_DIM + x] <= (gfloat)NOTCH;
				/* the river keeps its bed, NOTCH_DEPTH under the level at
				 * most (a deep valley under a long span is filled to there:
				 * the trestle's piles are 7 m tall) */
				target = river && heights[k] < lv ? MAX(heights[k], lv - notch_depth) : lv;
				heights[k] += (target - heights[k]) * w;
				if (classic != NULL) {
					target = river && classic[k] < lv ? MAX(classic[k], lv - notch_depth) : lv;
					classic[k] += (target - classic[k]) * w;
				}
				any = TRUE;
			}
		}
		if (any)
			changed++;
	}

	/* no corridor's ground over the lowest level standing on it */
	for (k = 0; k < (gsize)HDIM * HDIM; k++) {
		if (isnan(lowest[k]))
			continue;
		x = (gint)(k % HDIM);
		y = (gint)(k / HDIM);
		if (rect != NULL && rect->x_max > rect->x_min && (gfloat)x >= rect->x_min &&
		    (gfloat)x <= rect->x_max && (gfloat)y >= rect->y_min && (gfloat)y <= rect->y_max)
			continue;
		heights[k] = MIN(heights[k], lowest[k]);
		if (classic != NULL)
			classic[k] = MIN(classic[k], lowest[k]);
	}
	return changed;
}
