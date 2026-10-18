/*
 * test-arena2-spirit.c - the spirit healers' coverage of the real map
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Opt-in (M21 unit U21.6; built by the tests/arena2 pattern rule and run
 * by `make test-arena2`): uses $LIBREFALL_ARENA2 or the autodetected
 * install and skips without one.  Places the spirit healers of the real
 * MAPS.BSA (lf_spirit_healers_collect()) and measures, over every region,
 * the straight-line distance from every settlement (city, hamlet,
 * village) and from every location to its nearest healer: the maximum
 * and the median, printed and bounded (LF_SPIRIT_TOWN_REACH and
 * LF_SPIRIT_WILD_REACH).  Nothing is written.
 */

#include "librefall.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static gchar *arena2 = NULL;

static const gchar *
require_arena2(void)
{
	if (arena2 == NULL)
		g_test_skip("no Daggerfall data (set LIBREFALL_ARENA2 or install it)");
	return arena2;
}

static gint
compare_doubles(
	gconstpointer a,
	gconstpointer b
){
	gdouble x;
	gdouble y;

	x = *(const gdouble *)a;
	y = *(const gdouble *)b;
	return x < y ? -1 : x > y ? 1 : 0;
}

/* the nearest healer's straight-line distance in map pixels */
static gdouble
nearest(
	GPtrArray *healers,
	gint       x,
	gint       y
){
	gdouble best;
	guint i;

	best = G_MAXDOUBLE;
	for (i = 0; i < healers->len; i++) {
		const LfSpiritHealer *healer;

		healer = (const LfSpiritHealer *)g_ptr_array_index(healers, i);
		best = MIN(best, hypot((gdouble)(healer->map_x - x), (gdouble)(healer->map_y - y)));
	}
	return best;
}

static gboolean
is_settlement(LfLocationType type)
{
	return type == LF_LOCATION_TYPE_TOWN_CITY || type == LF_LOCATION_TYPE_TOWN_HAMLET ||
	       type == LF_LOCATION_TYPE_TOWN_VILLAGE;
}

static void
test_healer_coverage(void)
{
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(GPtrArray) healers = NULL;
	g_autoptr(GPtrArray) again = NULL;
	g_autoptr(GArray) towns = NULL;
	g_autoptr(GArray) places = NULL;
	g_autoptr(GError) error = NULL;
	guint kinds[4];
	gdouble town_max;
	gdouble place_max;
	gdouble town_median;
	gdouble place_median;
	guint r;
	guint i;

	if (require_arena2() == NULL)
		return;
	vfs = lf_vfs_new(arena2);
	bytes = lf_vfs_map_arena2(vfs, "MAPS.BSA", &error);
	g_assert_no_error(error);
	maps = lf_maps_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);

	healers = lf_spirit_healers_collect(maps, &error);
	g_assert_no_error(error);
	g_assert_nonnull(healers);
	g_assert_cmpuint(healers->len, >, 0);
	memset(kinds, 0, sizeof(kinds));
	for (i = 0; i < healers->len; i++)
		kinds[((const LfSpiritHealer *)g_ptr_array_index(healers, i))->kind]++;

	/* --- deterministic: the same map, the same healers --- */
	again = lf_spirit_healers_collect(maps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(again->len, ==, healers->len);
	for (i = 0; i < healers->len; i++) {
		const LfSpiritHealer *a;
		const LfSpiritHealer *b;

		a = (const LfSpiritHealer *)g_ptr_array_index(healers, i);
		b = (const LfSpiritHealer *)g_ptr_array_index(again, i);
		g_assert_cmpint(a->map_x, ==, b->map_x);
		g_assert_cmpint(a->map_y, ==, b->map_y);
		g_assert_cmpint(a->kind, ==, b->kind);
	}

	/* --- every settlement and every location, every region --- */
	towns = g_array_new(FALSE, FALSE, sizeof(gdouble));
	places = g_array_new(FALSE, FALSE, sizeof(gdouble));
	for (r = 0; r < lf_maps_file_get_region_count(maps); r++) {
		g_autoptr(LfRegion) region = NULL;
		const LfLocationSummary *summaries;
		guint n;

		region = lf_maps_file_get_region(maps, r, &error);
		g_assert_no_error(error);
		summaries = lf_region_get_locations(region, &n);
		for (i = 0; i < n; i++) {
			gdouble d;

			d = nearest(healers, summaries[i].map_pixel_x, summaries[i].map_pixel_y);
			g_array_append_val(places, d);
			if (is_settlement(summaries[i].location_type))
				g_array_append_val(towns, d);
		}
	}
	g_assert_cmpuint(towns->len, >, 0);
	g_array_sort(towns, compare_doubles);
	g_array_sort(places, compare_doubles);
	town_max = g_array_index(towns, gdouble, towns->len - 1);
	town_median = g_array_index(towns, gdouble, towns->len / 2);
	place_max = g_array_index(places, gdouble, places->len - 1);
	place_median = g_array_index(places, gdouble, places->len / 2);
	g_test_message("spirit healers: %u (temple %u, graveyard %u, town %u, wayside %u)", healers->len,
	               kinds[LF_SPIRIT_SITE_TEMPLE], kinds[LF_SPIRIT_SITE_GRAVEYARD], kinds[LF_SPIRIT_SITE_TOWN],
	               kinds[LF_SPIRIT_SITE_WAYSIDE]);
	g_test_message("settlements %u: nearest healer max %.2f px (%.0f m), median %.2f px (%.0f m)",
	               towns->len, town_max, town_max * 819.2, town_median, town_median * 819.2);
	g_test_message("locations %u: nearest healer max %.2f px (%.0f m), median %.2f px (%.0f m)",
	               places->len, place_max, place_max * 819.2, place_median, place_median * 819.2);

	/* --- the bounds the placement promises --- */
	g_assert_cmpfloat(town_max, <=, LF_SPIRIT_TOWN_REACH);
	g_assert_cmpfloat(place_max, <=, LF_SPIRIT_WILD_REACH);
	g_assert_cmpfloat(town_median, <=, 1.0);
	/* more healers than the temples and graveyards alone, fewer than the places */
	g_assert_cmpuint(kinds[LF_SPIRIT_SITE_TOWN], >, 0);
	g_assert_cmpuint(healers->len, <, places->len);
}

int
main(
	int    argc,
	char **argv
){
	g_autoptr(LfInstallLocator) locator = NULL;
	g_autoptr(LfInstall) install = NULL;

	/* find the install ($LIBREFALL_ARENA2 first) before the isolation
	 * hides the home directory */
	locator = lf_install_locator_new();
	install = lf_install_locator_resolve(locator, NULL);
	if (install != NULL)
		arena2 = g_strdup(lf_install_get_arena2_path(install));

	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	g_test_add_func("/arena2/spirit/healer-coverage", test_healer_coverage);
	return g_test_run();
}
