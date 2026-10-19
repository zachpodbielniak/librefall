/*
 * lf-overhauls.c - the replacement packs on disk and their order
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A pack is a directory in Daggerfall Unity's StreamingAssets layout
 * (Textures/, Textures/Img/, Textures/CifRci/, Sound/, Fonts/); the scan
 * counts what each holds so the picker can say what it replaces.  The
 * order and the disabled set live in the configuration, so a plain
 * `--set replacements.disabled=[...]` works as well as the picker.
 */

#include "librefall.h"

#include <string.h>

G_DEFINE_FLAGS_TYPE(LfPackContents, lf_pack_contents,
	G_DEFINE_ENUM_VALUE(LF_PACK_CONTENT_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_PACK_CONTENT_TEXTURES, "textures"),
	G_DEFINE_ENUM_VALUE(LF_PACK_CONTENT_IMAGES, "images"),
	G_DEFINE_ENUM_VALUE(LF_PACK_CONTENT_CIF, "cif"),
	G_DEFINE_ENUM_VALUE(LF_PACK_CONTENT_SOUNDS, "sounds"),
	G_DEFINE_ENUM_VALUE(LF_PACK_CONTENT_MUSIC, "music"),
	G_DEFINE_ENUM_VALUE(LF_PACK_CONTENT_FONTS, "fonts"))

/* how deep the scan looks for files (as the VFS pack index) */
#define SCAN_DEPTH (8)

gchar *
lf_pack_contents_describe(LfPackContents contents)
{
	GPtrArray *parts;
	gchar *text;

	if (contents == LF_PACK_CONTENT_NONE)
		return g_strdup("nothing");

	parts = g_ptr_array_new();
	if (contents & LF_PACK_CONTENT_TEXTURES)
		g_ptr_array_add(parts, (gpointer)"textures");
	if (contents & (LF_PACK_CONTENT_IMAGES | LF_PACK_CONTENT_CIF | LF_PACK_CONTENT_FONTS))
		g_ptr_array_add(parts, (gpointer)"UI");
	if (contents & LF_PACK_CONTENT_SOUNDS)
		g_ptr_array_add(parts, (gpointer)"sounds");
	if (contents & LF_PACK_CONTENT_MUSIC)
		g_ptr_array_add(parts, (gpointer)"music");
	g_ptr_array_add(parts, NULL);
	text = g_strjoinv(", ", (gchar **)parts->pdata);
	g_ptr_array_free(parts, TRUE);
	return text;
}

/* --- LfOverhaulPack --- */

struct _LfOverhaulPack {
	gint            ref_count;
	gchar          *id;
	gchar          *path;
	LfPackContents  contents;
	guint           files;
};

G_DEFINE_BOXED_TYPE(LfOverhaulPack, lf_overhaul_pack, lf_overhaul_pack_ref, lf_overhaul_pack_unref)

LfOverhaulPack *
lf_overhaul_pack_ref(LfOverhaulPack *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_overhaul_pack_unref(LfOverhaulPack *self)
{
	g_return_if_fail(self != NULL);
	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->id);
	g_free(self->path);
	g_free(self);
}

const gchar *
lf_overhaul_pack_get_id(LfOverhaulPack *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->id;
}

const gchar *
lf_overhaul_pack_get_path(LfOverhaulPack *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->path;
}

LfPackContents
lf_overhaul_pack_get_contents(LfOverhaulPack *self)
{
	g_return_val_if_fail(self != NULL, LF_PACK_CONTENT_NONE);
	return self->contents;
}

guint
lf_overhaul_pack_get_file_count(LfOverhaulPack *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->files;
}

/* --- classifying files --- */

/* @name ends with @suffix, ignoring ASCII case */
static gboolean
has_suffix_ci(
	const gchar *name,
	const gchar *suffix
){
	gsize n;
	gsize m;

	n = strlen(name);
	m = strlen(suffix);
	return n >= m && g_ascii_strcasecmp(name + n - m, suffix) == 0;
}

/*
 * classify:
 * What a file at @relative (lower case, '/'-separated, from the pack
 * root) replaces, following the lookups of lf-dfu-loose.c.
 */
static LfPackContents
classify(const gchar *relative)
{
	const gchar *base;

	base = strrchr(relative, '/');
	base = base != NULL ? base + 1 : relative;

	if (g_str_has_prefix(relative, "textures/img/"))
		return has_suffix_ci(base, ".png") ? LF_PACK_CONTENT_IMAGES : LF_PACK_CONTENT_NONE;
	if (g_str_has_prefix(relative, "textures/cifrci/"))
		return has_suffix_ci(base, ".png") ? LF_PACK_CONTENT_CIF : LF_PACK_CONTENT_NONE;
	if (g_str_has_prefix(relative, "textures/")) {
		/* Textures/210_3-0.png, sidecars, and the older textures/TEXTURE.nnn/r-f.png */
		if (has_suffix_ci(base, ".png") || has_suffix_ci(base, ".xml"))
			return LF_PACK_CONTENT_TEXTURES;
		return LF_PACK_CONTENT_NONE;
	}
	if (g_str_has_prefix(relative, "sound/") && strchr(relative + 6, '/') == NULL) {
		if (g_str_has_prefix(base, "song_") &&
		    (has_suffix_ci(base, ".ogg") || has_suffix_ci(base, ".mid")))
			return LF_PACK_CONTENT_MUSIC;
		if (has_suffix_ci(base, ".wav") || has_suffix_ci(base, ".ogg") || has_suffix_ci(base, ".mp3"))
			return LF_PACK_CONTENT_SOUNDS;
		return LF_PACK_CONTENT_NONE;
	}
	if (g_str_has_prefix(relative, "fonts/") && has_suffix_ci(base, ".fnt"))
		return LF_PACK_CONTENT_FONTS;
	return LF_PACK_CONTENT_NONE;
}

/* walks @dir counting what its files replace */
static void
scan_tree(
	const gchar    *dir,
	const gchar    *prefix,
	guint           depth,
	LfPackContents *contents,
	guint          *files
){
	g_autoptr(GDir) handle = NULL;
	const gchar *entry;

	if (depth > SCAN_DEPTH)
		return;
	handle = g_dir_open(dir, 0, NULL);
	if (handle == NULL)
		return;
	while ((entry = g_dir_read_name(handle)) != NULL) {
		g_autofree gchar *full = NULL;
		g_autofree gchar *relative = NULL;

		full = g_build_filename(dir, entry, NULL);
		relative = prefix != NULL ? g_strconcat(prefix, "/", entry, NULL) : g_ascii_strdown(entry, -1);
		if (prefix != NULL) {
			gchar *lower;

			lower = g_ascii_strdown(relative, -1);
			g_free(relative);
			relative = lower;
		}
		if (g_file_test(full, G_FILE_TEST_IS_DIR)) {
			scan_tree(full, relative, depth + 1, contents, files);
		} else if (g_file_test(full, G_FILE_TEST_IS_REGULAR)) {
			LfPackContents kind;

			kind = classify(relative);
			if (kind != LF_PACK_CONTENT_NONE) {
				*contents |= kind;
				(*files)++;
			}
		}
	}
}

/* @name is one of the StreamingAssets directories librefall reads */
static gboolean
is_category_dir(const gchar *name)
{
	return g_ascii_strcasecmp(name, LF_DFU_TEXTURES_DIR) == 0 ||
	       g_ascii_strcasecmp(name, LF_DFU_SOUND_DIR) == 0 ||
	       g_ascii_strcasecmp(name, LF_DFU_FONTS_DIR) == 0;
}

/* a pack for @path, or NULL when it holds nothing librefall reads */
static LfOverhaulPack *
make_pack(
	const gchar *id,
	const gchar *path,
	gboolean     root_only
){
	LfOverhaulPack *pack;
	LfPackContents contents;
	guint files;

	contents = LF_PACK_CONTENT_NONE;
	files = 0;
	if (root_only) {
		g_autoptr(GDir) handle = NULL;
		const gchar *entry;

		/* the loose pack: only the category directories of the root */
		handle = g_dir_open(path, 0, NULL);
		while (handle != NULL && (entry = g_dir_read_name(handle)) != NULL) {
			g_autofree gchar *full = g_build_filename(path, entry, NULL);
			g_autofree gchar *lower = g_ascii_strdown(entry, -1);

			if (is_category_dir(entry) && g_file_test(full, G_FILE_TEST_IS_DIR))
				scan_tree(full, lower, 1, &contents, &files);
		}
	} else {
		scan_tree(path, NULL, 0, &contents, &files);
	}
	if (contents == LF_PACK_CONTENT_NONE)
		return NULL;

	pack = g_new0(LfOverhaulPack, 1);
	pack->ref_count = 1;
	pack->id = g_strdup(id);
	pack->path = g_strdup(path);
	pack->contents = contents;
	pack->files = files;
	return pack;
}

/* --- LfOverhauls --- */

struct _LfOverhauls {
	GObject    parent_instance;

	LfConfig  *config;
	GPtrArray *packs;   /* LfOverhaulPack*, the winner first */
};

enum {
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE(LfOverhauls, lf_overhauls, G_TYPE_OBJECT)

static void
lf_overhauls_dispose(GObject *object)
{
	LfOverhauls *self;

	self = LF_OVERHAULS(object);
	g_clear_object(&self->config);
	G_OBJECT_CLASS(lf_overhauls_parent_class)->dispose(object);
}

static void
lf_overhauls_finalize(GObject *object)
{
	LfOverhauls *self;

	self = LF_OVERHAULS(object);
	g_ptr_array_unref(self->packs);
	G_OBJECT_CLASS(lf_overhauls_parent_class)->finalize(object);
}

static void
lf_overhauls_class_init(LfOverhaulsClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_overhauls_dispose;
	object_class->finalize = lf_overhauls_finalize;

	/* LfOverhauls::changed (documented in lf-overhauls.h) */
	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lf_overhauls_init(LfOverhauls *self)
{
	self->packs = g_ptr_array_new_with_free_func((GDestroyNotify)lf_overhaul_pack_unref);
}

LfOverhauls *
lf_overhauls_new(LfConfig *config)
{
	LfOverhauls *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);

	self = (LfOverhauls *)g_object_new(LF_TYPE_OVERHAULS, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	return self;
}

LfConfig *
lf_overhauls_get_config(LfOverhauls *self)
{
	g_return_val_if_fail(LF_IS_OVERHAULS(self), NULL);
	return self->config;
}

/* the configured directory, "~" expanded; NULL when unset */
static gchar *
configured_directory(LfOverhauls *self)
{
	g_autofree gchar *dir = NULL;

	g_object_get(self->config, "replacements-dir", &dir, NULL);
	if (dir == NULL || dir[0] == '\0')
		return NULL;
	return lf_fs_expand_home(dir, g_get_home_dir());
}

gchar *
lf_overhauls_get_directory(LfOverhauls *self)
{
	gchar *dir;

	g_return_val_if_fail(LF_IS_OVERHAULS(self), NULL);

	dir = configured_directory(self);
	if (dir != NULL)
		return dir;
	return g_build_filename(g_get_user_data_dir(), "librefall", "replacements", NULL);
}

/* @list holds @id */
static gboolean
strv_has(
	gchar       **list,
	const gchar  *id
){
	guint i;

	for (i = 0; list != NULL && list[i] != NULL; i++) {
		if (g_strcmp0(list[i], id) == 0)
			return TRUE;
	}
	return FALSE;
}

/* position of @id in `replacements.order`, G_MAXINT when unnamed */
static gint
order_rank(
	gchar       **order,
	const gchar  *id
){
	guint i;

	for (i = 0; order != NULL && order[i] != NULL; i++) {
		if (g_strcmp0(order[i], id) == 0)
			return (gint)i;
	}
	return G_MAXINT;
}

static gint
compare_packs(
	gconstpointer a,
	gconstpointer b,
	gpointer      user_data
){
	LfOverhaulPack *pa;
	LfOverhaulPack *pb;
	gchar **order;
	gint ra;
	gint rb;

	pa = *(LfOverhaulPack * const *)a;
	pb = *(LfOverhaulPack * const *)b;
	order = (gchar **)user_data;
	ra = order_rank(order, pa->id);
	rb = order_rank(order, pb->id);
	if (ra != rb)
		return ra < rb ? -1 : 1;
	return g_ascii_strcasecmp(pa->id, pb->id);
}

/* sorts the packs by `replacements.order`, then by id */
static void
sort_packs(LfOverhauls *self)
{
	g_auto(GStrv) order = NULL;

	g_object_get(self->config, "replacements-order", &order, NULL);
	g_ptr_array_sort_with_data(self->packs, compare_packs, order);
}

/*
 * lf_overhauls_scan:
 * 1. the directory (an explicit one must exist);
 * 2. the loose pack of the root's own category directories;
 * 3. one pack per other subdirectory holding replacement files;
 * 4. the configured order.
 */
gboolean
lf_overhauls_scan(
	LfOverhauls  *self,
	GError      **error
){
	g_autofree gchar *explicit_dir = NULL;
	g_autofree gchar *dir = NULL;
	g_autoptr(GDir) handle = NULL;
	g_autoptr(GPtrArray) names = NULL;
	LfOverhaulPack *loose;
	const gchar *entry;
	guint i;

	g_return_val_if_fail(LF_IS_OVERHAULS(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	g_ptr_array_set_size(self->packs, 0);

	/* --- 1. the directory --- */
	explicit_dir = configured_directory(self);
	dir = lf_overhauls_get_directory(self);
	if (!g_file_test(dir, G_FILE_TEST_IS_DIR)) {
		g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
		if (explicit_dir != NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
			            "replacements.dir %s is not a directory", explicit_dir);
			return FALSE;
		}
		return TRUE;
	}

	/* --- 2. loose files straight in the directory --- */
	loose = make_pack(LF_OVERHAULS_LOOSE_PACK_ID, dir, TRUE);
	if (loose != NULL)
		g_ptr_array_add(self->packs, loose);

	/* --- 3. one pack per subdirectory, in a stable order --- */
	names = g_ptr_array_new_with_free_func(g_free);
	handle = g_dir_open(dir, 0, NULL);
	while (handle != NULL && (entry = g_dir_read_name(handle)) != NULL)
		g_ptr_array_add(names, g_strdup(entry));
	g_ptr_array_sort_values(names, (GCompareFunc)g_strcmp0);
	for (i = 0; i < names->len; i++) {
		const gchar *name = (const gchar *)g_ptr_array_index(names, i);
		g_autofree gchar *path = g_build_filename(dir, name, NULL);
		LfOverhaulPack *pack;

		if (name[0] == '.' || is_category_dir(name) || !g_file_test(path, G_FILE_TEST_IS_DIR))
			continue;
		if (g_strcmp0(name, LF_OVERHAULS_LOOSE_PACK_ID) == 0 && loose != NULL) {
			g_warning("replacements: the directory %s is shadowed by the loose files of %s",
			          path, dir);
			continue;
		}
		pack = make_pack(name, path, FALSE);
		if (pack == NULL) {
			g_debug("replacements: %s holds no files librefall reads", path);
			continue;
		}
		g_ptr_array_add(self->packs, pack);
	}

	/* --- 4. the order --- */
	sort_packs(self);
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
	return TRUE;
}

GPtrArray *
lf_overhauls_get_packs(LfOverhauls *self)
{
	g_return_val_if_fail(LF_IS_OVERHAULS(self), NULL);
	return self->packs;
}

LfOverhaulPack *
lf_overhauls_find(
	LfOverhauls *self,
	const gchar *id
){
	guint i;

	g_return_val_if_fail(LF_IS_OVERHAULS(self), NULL);
	g_return_val_if_fail(id != NULL, NULL);

	for (i = 0; i < self->packs->len; i++) {
		LfOverhaulPack *pack = (LfOverhaulPack *)g_ptr_array_index(self->packs, i);

		if (g_strcmp0(pack->id, id) == 0)
			return pack;
	}
	return NULL;
}

gboolean
lf_overhauls_is_enabled(
	LfOverhauls *self,
	const gchar *id
){
	g_auto(GStrv) disabled = NULL;

	g_return_val_if_fail(LF_IS_OVERHAULS(self), FALSE);
	g_return_val_if_fail(id != NULL, FALSE);

	if (lf_overhauls_find(self, id) == NULL)
		return FALSE;
	g_object_get(self->config, "replacements-disabled", &disabled, NULL);
	return !strv_has(disabled, id);
}

gboolean
lf_overhauls_set_enabled(
	LfOverhauls *self,
	const gchar *id,
	gboolean     enabled
){
	g_auto(GStrv) disabled = NULL;
	g_autoptr(GPtrArray) next = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_OVERHAULS(self), FALSE);
	g_return_val_if_fail(id != NULL, FALSE);

	if (lf_overhauls_find(self, id) == NULL)
		return FALSE;

	/* the disabled list without @id, then with it when switched off */
	g_object_get(self->config, "replacements-disabled", &disabled, NULL);
	next = g_ptr_array_new();
	for (i = 0; disabled != NULL && disabled[i] != NULL; i++) {
		if (g_strcmp0(disabled[i], id) != 0)
			g_ptr_array_add(next, disabled[i]);
	}
	if (!enabled)
		g_ptr_array_add(next, (gpointer)id);
	g_ptr_array_add(next, NULL);
	g_object_set(self->config, "replacements-disabled", (gchar **)next->pdata, NULL);
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
	return TRUE;
}

gboolean
lf_overhauls_move(
	LfOverhauls *self,
	const gchar *id,
	gint         delta
){
	g_autoptr(GPtrArray) order = NULL;
	LfOverhaulPack *pack;
	gint from;
	gint to;
	guint i;

	g_return_val_if_fail(LF_IS_OVERHAULS(self), FALSE);
	g_return_val_if_fail(id != NULL, FALSE);

	pack = lf_overhauls_find(self, id);
	if (pack == NULL || delta == 0)
		return FALSE;
	from = -1;
	for (i = 0; i < self->packs->len; i++) {
		if (g_ptr_array_index(self->packs, i) == (gpointer)pack)
			from = (gint)i;
	}
	to = CLAMP(from + delta, 0, (gint)self->packs->len - 1);
	if (to == from)
		return FALSE;

	/* move in place, then store the whole order */
	lf_overhaul_pack_ref(pack);
	g_ptr_array_remove_index(self->packs, (guint)from);
	g_ptr_array_insert(self->packs, to, pack);
	order = g_ptr_array_new();
	for (i = 0; i < self->packs->len; i++)
		g_ptr_array_add(order, ((LfOverhaulPack *)g_ptr_array_index(self->packs, i))->id);
	g_ptr_array_add(order, NULL);
	g_object_set(self->config, "replacements-order", (gchar **)order->pdata, NULL);
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
	return TRUE;
}

guint
lf_overhauls_apply(
	LfOverhauls *self,
	LfVfs       *vfs
){
	gboolean enabled;
	guint mounted;
	guint i;

	g_return_val_if_fail(LF_IS_OVERHAULS(self), 0);
	g_return_val_if_fail(LF_IS_VFS(vfs), 0);

	lf_vfs_remove_packs(vfs);
	g_object_get(self->config, "replacements-enabled", &enabled, NULL);
	if (!enabled)
		return 0;

	/* the last pack goes in first: each one added sits above the last */
	mounted = 0;
	for (i = self->packs->len; i > 0; i--) {
		LfOverhaulPack *pack = (LfOverhaulPack *)g_ptr_array_index(self->packs, i - 1);

		if (!lf_overhauls_is_enabled(self, pack->id))
			continue;
		lf_vfs_add_pack(vfs, pack->path, pack->id);
		mounted++;
		g_debug("replacements: pack %s mounted (%u files)", pack->id, pack->files);
	}
	return mounted;
}

gboolean
lf_overhauls_save(
	LfOverhauls  *self,
	const gchar  *path,
	GError      **error
){
	g_autoptr(LfConfig) base = NULL;
	g_autofree gchar *target = NULL;
	g_autofree gchar *found = NULL;
	g_auto(GStrv) order = NULL;
	g_auto(GStrv) disabled = NULL;

	g_return_val_if_fail(LF_IS_OVERHAULS(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* the file as it is, so command line overrides are never written */
	target = path != NULL ? g_strdup(path) : lf_config_get_user_yaml_path();
	base = lf_config_new();
	found = g_file_test(target, G_FILE_TEST_EXISTS) ? g_strdup(target)
	                                                : (path == NULL ? lf_config_find_yaml(NULL) : NULL);
	if (found != NULL && !lf_config_load_yaml_file(base, found, error)) {
		g_prefix_error(error, "%s is not saved over: ", found);
		return FALSE;
	}
	g_object_get(self->config, "replacements-order", &order, "replacements-disabled", &disabled, NULL);
	g_object_set(base, "replacements-order", order, "replacements-disabled", disabled, NULL);
	return lf_config_save_yaml_file(base, target, error);
}

gchar *
lf_overhauls_describe(LfOverhauls *self)
{
	g_autofree gchar *dir = NULL;
	GString *out;
	gboolean enabled;
	guint i;

	g_return_val_if_fail(LF_IS_OVERHAULS(self), NULL);

	dir = lf_overhauls_get_directory(self);
	g_object_get(self->config, "replacements-enabled", &enabled, NULL);
	out = g_string_new(NULL);
	g_string_append_printf(out, "Replacement packs in %s%s:\n", dir,
	                       enabled ? "" : " (replacements.enabled is off: none is used)");
	if (self->packs->len == 0)
		g_string_append(out, "  none\n");
	for (i = 0; i < self->packs->len; i++) {
		LfOverhaulPack *pack = (LfOverhaulPack *)g_ptr_array_index(self->packs, i);
		g_autofree gchar *what = lf_pack_contents_describe(pack->contents);

		g_string_append_printf(out, "  %u. %s [%s] %s (%u file%s)\n", i + 1, pack->id,
		                       lf_overhauls_is_enabled(self, pack->id) ? "on" : "off", what,
		                       pack->files, pack->files == 1 ? "" : "s");
	}
	return g_string_free(out, FALSE);
}
