/*
 * test-m7-docs.c - documentation integrity checks (M7, U7.5)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Reads the source tree's docs/, README.org and src/ (never the user's
 * home or game data) and checks what the documentation promises:
 *
 *   - every directory of docs/ has a 00_index.org that links every page
 *     beside it and every sub-directory's index (no orphan pages);
 *   - every [[file:...]] link of docs/ and README.org resolves (links into
 *     the libregnum submodule only when it is checked out);
 *   - every public header (src/ ** / *.h without -private) is listed in
 *     docs/api/headers.org or named by some page of docs/, and every
 *     header row of headers.org points at an existing page;
 *   - the user manual names every configuration key of the LfConfig
 *     schema (docs/manual/options.org), every input action
 *     (docs/manual/controls.org) and every long command line option of
 *     src/main.c (docs/manual/command-line.org).
 *
 * The checkers are plain functions over a root directory that return the
 * problems they found, so the synthetic cases below prove that each one
 * reports an orphan, a dead link, an undocumented header and a missing
 * option.
 */

#include <librefall.h>

#include <glib/gstdio.h>
#include <string.h>

/* --- helpers --- */

/*
 * read_text:
 * The contents of @path, or NULL when it cannot be read.
 */
static gchar *
read_text(const gchar *path)
{
	gchar *text = NULL;

	if (!g_file_get_contents(path, &text, NULL, NULL))
		return NULL;
	return text;
}

/*
 * collect_files:
 * Appends to @out every regular file below @dir (recursively) whose name
 * ends in @suffix, as full paths.  Hidden entries are skipped.
 */
static void
collect_files(
	const gchar *dir,
	const gchar *suffix,
	GPtrArray   *out
){
	g_autoptr(GDir) handle = NULL;
	const gchar *name;

	handle = g_dir_open(dir, 0, NULL);
	if (handle == NULL)
		return;
	while ((name = g_dir_read_name(handle)) != NULL) {
		g_autofree gchar *path = NULL;

		if (name[0] == '.')
			continue;
		path = g_build_filename(dir, name, NULL);
		if (g_file_test(path, G_FILE_TEST_IS_DIR))
			collect_files(path, suffix, out);
		else if (g_str_has_suffix(name, suffix))
			g_ptr_array_add(out, g_steal_pointer(&path));
	}
}

/*
 * collect_dirs:
 * Appends @dir and every directory below it (recursively, hidden ones
 * skipped) to @out.
 */
static void
collect_dirs(
	const gchar *dir,
	GPtrArray   *out
){
	g_autoptr(GDir) handle = NULL;
	const gchar *name;

	g_ptr_array_add(out, g_strdup(dir));
	handle = g_dir_open(dir, 0, NULL);
	if (handle == NULL)
		return;
	while ((name = g_dir_read_name(handle)) != NULL) {
		g_autofree gchar *path = NULL;

		if (name[0] == '.')
			continue;
		path = g_build_filename(dir, name, NULL);
		if (g_file_test(path, G_FILE_TEST_IS_DIR))
			collect_dirs(path, out);
	}
}

/*
 * index_links:
 * TRUE when @index_text links @target ("file:TARGET" followed by "]" or
 * "::"), so "file:a.org" does not count for "file:a.org.bak".
 */
static gboolean
index_links(
	const gchar *index_text,
	const gchar *target
){
	g_autofree gchar *needle = NULL;
	const gchar *at;
	gsize len;

	needle = g_strconcat("file:", target, NULL);
	len = strlen(needle);
	for (at = strstr(index_text, needle); at != NULL; at = strstr(at + 1, needle)) {
		if (at[len] == ']' || (at[len] == ':' && at[len + 1] == ':'))
			return TRUE;
	}
	return FALSE;
}

/*
 * report:
 * Prints @problems as test messages and returns their count.
 */
static guint
report(GPtrArray *problems)
{
	guint i;

	for (i = 0; i < problems->len; i++)
		g_test_message("%s", (const gchar *)g_ptr_array_index(problems, i));
	return problems->len;
}

/* --- checkers --- */

/*
 * check_indexes:
 * Every directory below @docs has 00_index.org; every other .org file
 * of a directory is linked from that directory's index; every
 * sub-directory's 00_index.org is linked from its parent's index.
 */
static GPtrArray *
check_indexes(const gchar *docs)
{
	GPtrArray *problems;
	g_autoptr(GPtrArray) dirs = NULL;
	guint i;

	problems = g_ptr_array_new_with_free_func(g_free);
	dirs = g_ptr_array_new_with_free_func(g_free);
	collect_dirs(docs, dirs);

	for (i = 0; i < dirs->len; i++) {
		const gchar *dir = (const gchar *)g_ptr_array_index(dirs, i);
		g_autofree gchar *index = NULL;
		g_autofree gchar *text = NULL;
		g_autoptr(GDir) handle = NULL;
		const gchar *name;

		index = g_build_filename(dir, "00_index.org", NULL);
		text = read_text(index);
		if (text == NULL) {
			g_ptr_array_add(problems, g_strdup_printf("no 00_index.org in %s", dir));
			continue;
		}

		/* this directory's pages and sub-directories */
		handle = g_dir_open(dir, 0, NULL);
		while (handle != NULL && (name = g_dir_read_name(handle)) != NULL) {
			g_autofree gchar *path = NULL;
			g_autofree gchar *sub_index = NULL;

			if (name[0] == '.')
				continue;
			path = g_build_filename(dir, name, NULL);
			if (g_file_test(path, G_FILE_TEST_IS_DIR)) {
				sub_index = g_strconcat(name, "/00_index.org", NULL);
				if (!index_links(text, sub_index))
					g_ptr_array_add(problems,
						g_strdup_printf("%s does not link %s", index, sub_index));
				continue;
			}
			if (!g_str_has_suffix(name, ".org") || g_strcmp0(name, "00_index.org") == 0)
				continue;
			if (!index_links(text, name))
				g_ptr_array_add(problems,
					g_strdup_printf("orphan page %s (not linked from %s)", path, index));
		}
	}
	return problems;
}

/*
 * check_links_in:
 * Every [[file:TARGET]] / [[file:TARGET][label]] of @file resolves
 * relative to its directory ("::search" suffixes dropped).  A target
 * inside a "deps" directory that is not checked out (an uninitialized
 * submodule) is skipped.
 */
static void
check_links_in(
	const gchar *file,
	GPtrArray   *problems
){
	g_autofree gchar *text = NULL;
	g_autofree gchar *dir = NULL;
	g_autoptr(GRegex) regex = NULL;
	g_autoptr(GMatchInfo) match = NULL;

	text = read_text(file);
	if (text == NULL) {
		g_ptr_array_add(problems, g_strdup_printf("cannot read %s", file));
		return;
	}
	dir = g_path_get_dirname(file);
	regex = g_regex_new("\\[\\[file:([^]]+)\\]", 0, 0, NULL);
	g_assert_nonnull(regex);

	g_regex_match(regex, text, 0, &match);
	while (g_match_info_matches(match)) {
		g_autofree gchar *target = NULL;
		g_autofree gchar *path = NULL;
		g_autofree gchar *canonical = NULL;
		gchar *search;

		target = g_match_info_fetch(match, 1);
		search = strstr(target, "::");
		if (search != NULL)
			*search = '\0';
		path = g_build_filename(dir, target, NULL);
		canonical = g_canonicalize_filename(path, NULL);

		if (!g_file_test(canonical, G_FILE_TEST_EXISTS)) {
			const gchar *deps;
			gboolean skip;

			/* a submodule that is not checked out has an empty directory */
			skip = FALSE;
			deps = strstr(canonical, "/deps/");
			if (deps != NULL) {
				g_autofree gchar *module = NULL;
				const gchar *end;

				end = strchr(deps + strlen("/deps/"), '/');
				module = end != NULL ? g_strndup(canonical, (gsize)(end - canonical))
				                     : g_strdup(canonical);
				if (!g_file_test(module, G_FILE_TEST_IS_DIR)) {
					skip = TRUE;
				} else {
					g_autofree gchar *makefile = NULL;

					makefile = g_build_filename(module, "Makefile", NULL);
					skip = !g_file_test(makefile, G_FILE_TEST_EXISTS);
				}
			}
			if (!skip)
				g_ptr_array_add(problems,
					g_strdup_printf("%s: dead link file:%s", file, target));
		}
		g_match_info_next(match, NULL);
	}
}

/*
 * check_links:
 * check_links_in() for every .org file below @docs and for each extra
 * file of the NULL-terminated @extra list.
 */
static GPtrArray *
check_links(
	const gchar         *docs,
	const gchar * const *extra
){
	GPtrArray *problems;
	g_autoptr(GPtrArray) files = NULL;
	guint i;

	problems = g_ptr_array_new_with_free_func(g_free);
	files = g_ptr_array_new_with_free_func(g_free);
	collect_files(docs, ".org", files);
	for (i = 0; i < files->len; i++)
		check_links_in((const gchar *)g_ptr_array_index(files, i), problems);
	for (i = 0; extra != NULL && extra[i] != NULL; i++)
		check_links_in(extra[i], problems);
	return problems;
}

/*
 * check_headers:
 * Every public header below @src (not *-private.h; the generated
 * lf-version.h is documented through lf-version.h.in) is named in
 * @docs/api/headers.org by its path relative to @src, or by its file
 * name in any page of @docs; every "| =path= | [[file:PAGE]" row of
 * headers.org names an existing header.
 */
static GPtrArray *
check_headers(
	const gchar *src,
	const gchar *docs
){
	GPtrArray *problems;
	g_autoptr(GPtrArray) headers = NULL;
	g_autoptr(GPtrArray) pages = NULL;
	g_autoptr(GString) all_docs = NULL;
	g_autofree gchar *map_path = NULL;
	g_autofree gchar *map = NULL;
	gsize src_len;
	guint i;

	problems = g_ptr_array_new_with_free_func(g_free);
	headers = g_ptr_array_new_with_free_func(g_free);
	pages = g_ptr_array_new_with_free_func(g_free);
	all_docs = g_string_new(NULL);

	map_path = g_build_filename(docs, "api", "headers.org", NULL);
	map = read_text(map_path);
	if (map == NULL) {
		g_ptr_array_add(problems, g_strdup_printf("cannot read %s", map_path));
		return problems;
	}

	/* every page's text, for headers documented by file name */
	collect_files(docs, ".org", pages);
	for (i = 0; i < pages->len; i++) {
		g_autofree gchar *text = NULL;

		text = read_text((const gchar *)g_ptr_array_index(pages, i));
		if (text != NULL)
			g_string_append(all_docs, text);
	}

	collect_files(src, ".h", headers);
	src_len = strlen(src);
	for (i = 0; i < headers->len; i++) {
		const gchar *path = (const gchar *)g_ptr_array_index(headers, i);
		const gchar *rel;
		g_autofree gchar *base = NULL;
		g_autofree gchar *cell = NULL;

		base = g_path_get_basename(path);
		if (g_str_has_suffix(base, "-private.h") || g_strcmp0(base, "lf-version.h") == 0)
			continue;
		rel = path + src_len;
		while (*rel == G_DIR_SEPARATOR)
			rel++;
		cell = g_strdup_printf("| =%s= |", rel);
		if (strstr(map, cell) != NULL)
			continue;
		if (strstr(all_docs->str, base) != NULL || strstr(all_docs->str, rel) != NULL)
			continue;
		g_ptr_array_add(problems,
			g_strdup_printf("public header src/%s is not documented (add it to %s)", rel, map_path));
	}

	/* the rows of the map name existing headers */
	{
		g_autoptr(GRegex) regex = NULL;
		g_autoptr(GMatchInfo) match = NULL;

		regex = g_regex_new("^\\| =([^=]+\\.h(?:\\.in)?)= \\|", G_REGEX_MULTILINE, 0, NULL);
		g_assert_nonnull(regex);
		g_regex_match(regex, map, 0, &match);
		while (g_match_info_matches(match)) {
			g_autofree gchar *rel = NULL;
			g_autofree gchar *path = NULL;

			rel = g_match_info_fetch(match, 1);
			path = g_build_filename(src, rel, NULL);
			if (!g_file_test(path, G_FILE_TEST_EXISTS))
				g_ptr_array_add(problems,
					g_strdup_printf("%s lists src/%s, which does not exist", map_path, rel));
			g_match_info_next(match, NULL);
		}
	}
	return problems;
}

/*
 * check_names:
 * Every string of the NULL-terminated @names appears in @page as
 * =PREFIXNAME= (the org verbatim markup the manual uses) or, when
 * @prefix is "--", as "--NAME" anywhere.
 */
static GPtrArray *
check_names(
	const gchar         *page,
	const gchar * const *names,
	const gchar         *prefix
){
	GPtrArray *problems;
	g_autofree gchar *text = NULL;
	guint i;

	problems = g_ptr_array_new_with_free_func(g_free);
	text = read_text(page);
	if (text == NULL) {
		g_ptr_array_add(problems, g_strdup_printf("cannot read %s", page));
		return problems;
	}
	for (i = 0; names[i] != NULL; i++) {
		g_autofree gchar *needle = NULL;

		if (g_strcmp0(prefix, "--") == 0)
			needle = g_strconcat("--", names[i], NULL);
		else
			needle = g_strconcat("=", prefix, names[i], "=", NULL);
		if (strstr(text, needle) == NULL)
			g_ptr_array_add(problems,
				g_strdup_printf("%s does not mention %s", page, needle));
	}
	return problems;
}

/*
 * config_keys:
 * The keys of the LfConfig schema, from its org reference table
 * ("| =section.key= | ...").
 */
static gchar **
config_keys(void)
{
	g_autofree gchar *org = NULL;
	g_autoptr(GRegex) regex = NULL;
	g_autoptr(GMatchInfo) match = NULL;
	g_autoptr(GPtrArray) keys = NULL;

	org = lf_config_to_org_reference();
	keys = g_ptr_array_new();
	regex = g_regex_new("^\\| =([a-z0-9-]+\\.[a-z0-9-]+)= \\|", G_REGEX_MULTILINE, 0, NULL);
	g_assert_nonnull(regex);
	g_regex_match(regex, org, 0, &match);
	while (g_match_info_matches(match)) {
		g_ptr_array_add(keys, g_match_info_fetch(match, 1));
		g_match_info_next(match, NULL);
	}
	g_ptr_array_add(keys, NULL);
	return (gchar **)g_ptr_array_free(g_steal_pointer(&keys), FALSE);
}

/*
 * cli_options:
 * The long option names of the GOptionEntry table of @main_c
 * ('{ "name", ...' lines at the start of a line).
 */
static gchar **
cli_options(const gchar *main_c)
{
	g_autofree gchar *text = NULL;
	g_autoptr(GRegex) regex = NULL;
	g_autoptr(GMatchInfo) match = NULL;
	g_autoptr(GPtrArray) names = NULL;

	names = g_ptr_array_new();
	text = read_text(main_c);
	if (text != NULL) {
		regex = g_regex_new("^\\s*\\{ \"([a-z0-9-]+)\", ", G_REGEX_MULTILINE, 0, NULL);
		g_assert_nonnull(regex);
		g_regex_match(regex, text, 0, &match);
		while (g_match_info_matches(match)) {
			g_ptr_array_add(names, g_match_info_fetch(match, 1));
			g_match_info_next(match, NULL);
		}
	}
	g_ptr_array_add(names, NULL);
	return (gchar **)g_ptr_array_free(g_steal_pointer(&names), FALSE);
}

/* --- the source tree --- */

static void
test_tree_indexes(void)
{
	g_autofree gchar *docs = NULL;
	g_autoptr(GPtrArray) problems = NULL;

	docs = g_build_filename(LF_DEV_PROJECT_DIR, "docs", NULL);
	problems = check_indexes(docs);
	g_assert_cmpuint(report(problems), ==, 0);
}

static void
test_tree_links(void)
{
	g_autofree gchar *docs = NULL;
	g_autofree gchar *readme = NULL;
	g_autoptr(GPtrArray) problems = NULL;
	const gchar *extra[2];

	docs = g_build_filename(LF_DEV_PROJECT_DIR, "docs", NULL);
	readme = g_build_filename(LF_DEV_PROJECT_DIR, "README.org", NULL);
	extra[0] = readme;
	extra[1] = NULL;
	problems = check_links(docs, extra);
	g_assert_cmpuint(report(problems), ==, 0);
}

static void
test_tree_headers(void)
{
	g_autofree gchar *src = NULL;
	g_autofree gchar *docs = NULL;
	g_autoptr(GPtrArray) problems = NULL;

	src = g_build_filename(LF_DEV_PROJECT_DIR, "src", NULL);
	docs = g_build_filename(LF_DEV_PROJECT_DIR, "docs", NULL);
	problems = check_headers(src, docs);
	g_assert_cmpuint(report(problems), ==, 0);
}

static void
test_manual_options(void)
{
	g_auto(GStrv) keys = NULL;
	g_autofree gchar *page = NULL;
	g_autoptr(GPtrArray) problems = NULL;

	keys = config_keys();
	g_assert_cmpuint(g_strv_length(keys), >, 80);
	page = g_build_filename(LF_DEV_PROJECT_DIR, "docs", "manual", "options.org", NULL);
	problems = check_names(page, (const gchar * const *)keys, "");
	g_assert_cmpuint(report(problems), ==, 0);
}

static void
test_manual_controls(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_auto(GStrv) actions = NULL;
	g_autofree gchar *page = NULL;
	g_autoptr(GPtrArray) problems = NULL;

	config = lf_config_new();
	actions = lf_config_list_actions(config);
	g_assert_cmpuint(g_strv_length(actions), >, 30);
	page = g_build_filename(LF_DEV_PROJECT_DIR, "docs", "manual", "controls.org", NULL);
	problems = check_names(page, (const gchar * const *)actions, "");
	g_assert_cmpuint(report(problems), ==, 0);
}

static void
test_manual_command_line(void)
{
	g_auto(GStrv) options = NULL;
	g_autofree gchar *main_c = NULL;
	g_autofree gchar *page = NULL;
	g_autoptr(GPtrArray) problems = NULL;

	main_c = g_build_filename(LF_DEV_PROJECT_DIR, "src", "main.c", NULL);
	options = cli_options(main_c);
	g_assert_cmpuint(g_strv_length(options), >, 40);
	page = g_build_filename(LF_DEV_PROJECT_DIR, "docs", "manual", "command-line.org", NULL);
	problems = check_names(page, (const gchar * const *)options, "--");
	g_assert_cmpuint(report(problems), ==, 0);
}

/* --- the checkers find problems (synthetic trees) --- */

/*
 * write_file:
 * Writes @text to @dir/@name, creating directories.
 */
static void
write_file(
	const gchar *dir,
	const gchar *name,
	const gchar *text
){
	g_autofree gchar *path = NULL;
	g_autofree gchar *parent = NULL;

	path = g_build_filename(dir, name, NULL);
	parent = g_path_get_dirname(path);
	g_assert_cmpint(g_mkdir_with_parents(parent, 0755), ==, 0);
	g_assert_true(g_file_set_contents(path, text, -1, NULL));
}

/*
 * make_tree:
 * A temporary directory with docs/ and src/ for the synthetic cases.
 */
static gchar *
make_tree(void)
{
	g_autoptr(GError) error = NULL;
	gchar *root;

	root = g_dir_make_tmp("lf-test-m7-docs-XXXXXX", &error);
	g_assert_no_error(error);
	return root;
}

/*
 * remove_tree:
 * Deletes @root recursively (only the synthetic trees made here).
 */
static void
remove_tree(const gchar *root)
{
	g_autoptr(GDir) handle = NULL;
	const gchar *name;

	handle = g_dir_open(root, 0, NULL);
	while (handle != NULL && (name = g_dir_read_name(handle)) != NULL) {
		g_autofree gchar *path = NULL;

		path = g_build_filename(root, name, NULL);
		if (g_file_test(path, G_FILE_TEST_IS_DIR) && !g_file_test(path, G_FILE_TEST_IS_SYMLINK))
			remove_tree(path);
		else
			g_unlink(path);
	}
	g_rmdir(root);
}

static void
test_synthetic_indexes(void)
{
	g_autofree gchar *root = NULL;
	g_autofree gchar *docs = NULL;
	g_autoptr(GPtrArray) problems = NULL;

	root = make_tree();
	docs = g_build_filename(root, "docs", NULL);
	write_file(docs, "00_index.org", "- [[file:a.org][a.org]]\n- [[file:sub/00_index.org][sub/]]\n");
	write_file(docs, "a.org", "page a\n");
	write_file(docs, "sub/00_index.org", "- [[file:b.org::*Section][b]]\n");
	write_file(docs, "sub/b.org", "page b\n");
	problems = check_indexes(docs);
	g_assert_cmpuint(report(problems), ==, 0);
	g_ptr_array_unref(g_steal_pointer(&problems));

	/* an orphan page, a page whose name only prefixes a link, an unlinked
	 * sub-directory and one without an index */
	write_file(docs, "orphan.org", "nobody links me\n");
	write_file(docs, "a.org.org", "only a prefix of a.org matches\n");
	write_file(docs, "lost/00_index.org", "\n");
	write_file(docs, "bare/c.org", "no index here\n");
	problems = check_indexes(docs);
	g_assert_cmpuint(report(problems), ==, 5);

	remove_tree(root);
}

static void
test_synthetic_links(void)
{
	g_autofree gchar *root = NULL;
	g_autofree gchar *docs = NULL;
	g_autofree gchar *readme = NULL;
	g_autoptr(GPtrArray) problems = NULL;
	const gchar *extra[2];

	root = make_tree();
	docs = g_build_filename(root, "docs", NULL);
	readme = g_build_filename(root, "README.org", NULL);
	write_file(root, "README.org", "[[file:docs/a.org][a]] [[file:missing.org][gone]]\n");
	write_file(docs, "a.org",
		"[[file:b.org][b]] [[file:b.org::*Heading][b]] [[file:nope.org]]\n"
		"[[file:../deps/absent/docs/x.org][an uninitialized submodule]]\n"
		"[[https://example.org][not a file link]]\n");
	write_file(docs, "b.org", "b\n");

	/* a checked-out submodule: its dead links count */
	write_file(root, "deps/present/Makefile", "all:\n");
	write_file(docs, "c.org", "[[file:../deps/present/docs/y.org][dead]]\n");

	extra[0] = readme;
	extra[1] = NULL;
	problems = check_links(docs, extra);
	g_assert_cmpuint(report(problems), ==, 3);

	remove_tree(root);
}

static void
test_synthetic_headers(void)
{
	g_autofree gchar *root = NULL;
	g_autofree gchar *docs = NULL;
	g_autofree gchar *src = NULL;
	g_autoptr(GPtrArray) problems = NULL;

	root = make_tree();
	docs = g_build_filename(root, "docs", NULL);
	src = g_build_filename(root, "src", NULL);
	write_file(src, "world/lf-listed.h", "\n");
	write_file(src, "world/lf-named.h", "\n");
	write_file(src, "world/lf-named-private.h", "\n");
	write_file(src, "lf-version.h", "\n");
	write_file(docs, "api/headers.org", "| =world/lf-listed.h= | [[file:../world.org][world.org]] |\n");
	write_file(docs, "world.org", "the =lf-named.h= header\n");
	problems = check_headers(src, docs);
	g_assert_cmpuint(report(problems), ==, 0);
	g_ptr_array_unref(g_steal_pointer(&problems));

	/* an undocumented header and a row for a header that is gone */
	write_file(src, "world/lf-silent.h", "\n");
	write_file(docs, "api/headers.org",
		"| =world/lf-listed.h= | [[file:../world.org][world.org]] |\n"
		"| =world/lf-removed.h= | [[file:../world.org][world.org]] |\n");
	problems = check_headers(src, docs);
	g_assert_cmpuint(report(problems), ==, 2);

	remove_tree(root);
}

static void
test_synthetic_names(void)
{
	g_autofree gchar *root = NULL;
	g_autofree gchar *page = NULL;
	g_autoptr(GPtrArray) problems = NULL;
	const gchar *keys[] = { "video.fov", "video.width", "audio.soundfont", NULL };
	const gchar *flags[] = { "new-game", "no-window", "seed", NULL };

	root = make_tree();
	page = g_build_filename(root, "page.org", NULL);
	write_file(root, "page.org", "| =video.fov= | x |\n| =video.width-max= | y |\nrun with --new-game --seed 1\n");

	/* =video.width= must not match =video.width-max= */
	problems = check_names(page, keys, "");
	g_assert_cmpuint(report(problems), ==, 2);
	g_ptr_array_unref(g_steal_pointer(&problems));

	problems = check_names(page, flags, "--");
	g_assert_cmpuint(report(problems), ==, 1);
	g_ptr_array_unref(g_steal_pointer(&problems));

	/* a missing page is one problem, not a crash */
	problems = check_names("/nonexistent/lf-test-m7-docs.org", keys, "");
	g_assert_cmpuint(problems->len, ==, 1);

	remove_tree(root);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/m7-docs/tree/indexes", test_tree_indexes);
	g_test_add_func("/m7-docs/tree/links", test_tree_links);
	g_test_add_func("/m7-docs/tree/headers", test_tree_headers);
	g_test_add_func("/m7-docs/manual/options", test_manual_options);
	g_test_add_func("/m7-docs/manual/controls", test_manual_controls);
	g_test_add_func("/m7-docs/manual/command-line", test_manual_command_line);
	g_test_add_func("/m7-docs/synthetic/indexes", test_synthetic_indexes);
	g_test_add_func("/m7-docs/synthetic/links", test_synthetic_links);
	g_test_add_func("/m7-docs/synthetic/headers", test_synthetic_headers);
	g_test_add_func("/m7-docs/synthetic/names", test_synthetic_names);

	return g_test_run();
}
