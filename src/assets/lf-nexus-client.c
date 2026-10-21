/*
 * lf-nexus-client.c - download the player's asset packs from Nexus Mods
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Synchronous libsoup 3 calls: the fetch flags run before any game
 * starts, so there is no main loop to share.  The API key is sent only
 * to the API base URL and never appears in a message or an error.
 * Replies are untrusted: sizes are capped, JSON is checked field by
 * field, and a malformed reply is a GError, never a crash.
 */

#include "librefall.h"

#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <glib/gstdio.h>
#include <libsoup/soup.h>
#include <json-glib/json-glib.h>

/* the largest JSON reply accepted (files.json of a busy page is ~100 KiB) */
#define MAX_JSON_BYTES (16 * 1024 * 1024)

struct _LfNexusClient {
	GObject      parent_instance;

	gchar       *base_url;
	gchar       *api_key;
	gchar       *domain;
	SoupSession *session;
};

G_DEFINE_FINAL_TYPE(LfNexusClient, lf_nexus_client, G_TYPE_OBJECT)

/* ------------------------------------------------------------------ */
/* LfNexusFile                                                         */
/* ------------------------------------------------------------------ */

G_DEFINE_BOXED_TYPE(LfNexusFile, lf_nexus_file, lf_nexus_file_copy, lf_nexus_file_free)

LfNexusFile *
lf_nexus_file_copy(const LfNexusFile *self)
{
	LfNexusFile *copy;

	g_return_val_if_fail(self != NULL, NULL);
	copy = g_new0(LfNexusFile, 1);
	copy->file_id = self->file_id;
	copy->name = g_strdup(self->name);
	copy->version = g_strdup(self->version);
	copy->category = g_strdup(self->category);
	copy->file_name = g_strdup(self->file_name);
	copy->uploaded = self->uploaded;
	copy->size = self->size;
	return copy;
}

void
lf_nexus_file_free(LfNexusFile *self)
{
	if (self == NULL)
		return;
	g_free(self->name);
	g_free(self->version);
	g_free(self->category);
	g_free(self->file_name);
	g_free(self);
}

LfNexusFile *
lf_nexus_pick_file(
	LfAssetPack *pack,
	GPtrArray   *files
){
	LfNexusFile *best;
	guint i;

	g_return_val_if_fail(LF_IS_ASSET_PACK(pack), NULL);
	g_return_val_if_fail(files != NULL, NULL);

	best = NULL;
	for (i = 0; i < files->len; i++) {
		LfNexusFile *file;

		file = (LfNexusFile *)g_ptr_array_index(files, i);
		if (file == NULL || g_strcmp0(file->category, "MAIN") != 0)
			continue;
		if (!lf_asset_pack_matches_file(pack, file->name))
			continue;
		/* the newest upload; equal times keep the higher file id */
		if (best == NULL || file->uploaded > best->uploaded ||
		    (file->uploaded == best->uploaded && file->file_id > best->file_id))
			best = file;
	}
	return best;
}

/* ------------------------------------------------------------------ */
/* nxm:// links and the key                                            */
/* ------------------------------------------------------------------ */

/* a positive decimal that fits a guint */
static gboolean
parse_id(
	const gchar *text,
	guint       *out
){
	guint64 number;
	gchar *end;

	if (text == NULL || !g_ascii_isdigit(text[0]))
		return FALSE;
	number = g_ascii_strtoull(text, &end, 10);
	if (*end != '\0' || number == 0 || number > G_MAXINT)
		return FALSE;
	*out = (guint)number;
	return TRUE;
}

gboolean
lf_nexus_parse_nxm(
	const gchar  *uri,
	const gchar  *domain,
	guint        *nexus_mod,
	guint        *file_id,
	gchar       **key,
	gint64       *expires,
	GError      **error
){
	g_autoptr(GUri) parsed = NULL;
	g_autoptr(GHashTable) query = NULL;
	g_auto(GStrv) parts = NULL;
	const gchar *path;
	const gchar *value;

	g_return_val_if_fail(nexus_mod != NULL && file_id != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	*nexus_mod = 0;
	*file_id = 0;
	if (key != NULL)
		*key = NULL;
	if (expires != NULL)
		*expires = 0;

	parsed = g_uri_parse(uri != NULL ? uri : "", G_URI_FLAGS_NONE, NULL);
	if (parsed == NULL || g_ascii_strcasecmp(g_uri_get_scheme(parsed), "nxm") != 0 ||
	    g_uri_get_host(parsed) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "not an nxm:// link (nxm://GAME/mods/MOD/files/FILE?key=...)");
		return FALSE;
	}
	if (domain != NULL && g_ascii_strcasecmp(g_uri_get_host(parsed), domain) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "the nxm:// link is for the game \"%s\", not %s", g_uri_get_host(parsed), domain);
		return FALSE;
	}

	/* /mods/MOD/files/FILE */
	path = g_uri_get_path(parsed);
	parts = g_strsplit(path != NULL ? path : "", "/", -1);
	if (g_strv_length(parts) != 5 || parts[0][0] != '\0' ||
	    strcmp(parts[1], "mods") != 0 || strcmp(parts[3], "files") != 0 ||
	    !parse_id(parts[2], nexus_mod) || !parse_id(parts[4], file_id)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "the nxm:// link's path is not /mods/MOD/files/FILE");
		*nexus_mod = 0;
		*file_id = 0;
		return FALSE;
	}

	if (g_uri_get_query(parsed) != NULL) {
		query = g_uri_parse_params(g_uri_get_query(parsed), -1, "&", G_URI_PARAMS_NONE, NULL);
		if (query == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "the nxm:// link's query is malformed");
			return FALSE;
		}
		value = (const gchar *)g_hash_table_lookup(query, "key");
		if (key != NULL && value != NULL && value[0] != '\0')
			*key = g_strdup(value);
		value = (const gchar *)g_hash_table_lookup(query, "expires");
		if (expires != NULL && value != NULL) {
			gchar *end;
			gint64 number;

			number = g_ascii_strtoll(value, &end, 10);
			if (*end != '\0' || number < 0) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "the nxm:// link's expires is not a time");
				if (key != NULL)
					g_clear_pointer(key, g_free);
				return FALSE;
			}
			*expires = number;
		}
	}
	return TRUE;
}

gchar *
lf_nexus_read_api_key(
	LfConfig  *config,
	gchar    **source,
	GError   **error
){
	g_autofree gchar *configured = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	g_autoptr(GError) local = NULL;
	const gchar *env;
	gchar *newline;
	GStatBuf st;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);
	if (source != NULL)
		*source = NULL;

	env = g_getenv(LF_NEXUS_KEY_ENV);
	if (env != NULL && env[0] != '\0') {
		g_autofree gchar *trimmed = g_strstrip(g_strdup(env));

		if (trimmed[0] != '\0') {
			if (source != NULL)
				*source = g_strdup("$" LF_NEXUS_KEY_ENV);
			return g_steal_pointer(&trimmed);
		}
	}

	g_object_get(config, "assets-nexus-key-file", &configured, NULL);
	if (configured != NULL && configured[0] != '\0')
		path = lf_fs_expand_user_path(configured);
	else
		path = g_build_filename(g_get_user_config_dir(), "librefall", "nexus-api-key", NULL);

	if (!g_file_get_contents(path, &text, NULL, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "no Nexus Mods API key: set $" LF_NEXUS_KEY_ENV " or put your key "
		            "(https://www.nexusmods.com/users/myaccount?tab=api) in %s and chmod 600 it (%s)",
		            path, local->message);
		return NULL;
	}
	if (g_stat(path, &st) == 0 && (st.st_mode & 0077) != 0)
		g_message("assets: %s can be read by other users; chmod 600 it", path);

	newline = strpbrk(text, "\r\n");
	if (newline != NULL)
		*newline = '\0';
	g_strstrip(text);
	if (text[0] == '\0') {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no Nexus Mods API key: %s is empty", path);
		return NULL;
	}
	if (source != NULL)
		*source = g_strdup(path);
	return g_steal_pointer(&text);
}

/* ------------------------------------------------------------------ */
/* The client                                                          */
/* ------------------------------------------------------------------ */

static void
lf_nexus_client_finalize(GObject *object)
{
	LfNexusClient *self;

	self = LF_NEXUS_CLIENT(object);
	g_free(self->base_url);
	if (self->api_key != NULL) {
		/* the key does not linger in freed memory */
		memset(self->api_key, 0, strlen(self->api_key));
		g_free(self->api_key);
	}
	g_free(self->domain);
	g_clear_object(&self->session);
	G_OBJECT_CLASS(lf_nexus_client_parent_class)->finalize(object);
}

static void
lf_nexus_client_class_init(LfNexusClientClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_nexus_client_finalize;
}

static void
lf_nexus_client_init(LfNexusClient *self)
{
	g_autofree gchar *agent = NULL;

	agent = g_strdup_printf("librefall/%s", lf_get_version());
	self->session = soup_session_new();
	soup_session_set_user_agent(self->session, agent);
	soup_session_set_timeout(self->session, 120);
}

LfNexusClient *
lf_nexus_client_new(
	const gchar *base_url,
	const gchar *api_key,
	const gchar *game_domain
){
	LfNexusClient *self;
	gsize length;

	g_return_val_if_fail(base_url != NULL, NULL);
	g_return_val_if_fail(game_domain != NULL, NULL);

	self = (LfNexusClient *)g_object_new(LF_TYPE_NEXUS_CLIENT, NULL);
	self->base_url = g_strdup(base_url);
	length = strlen(self->base_url);
	while (length > 0 && self->base_url[length - 1] == '/')
		self->base_url[--length] = '\0';
	self->api_key = g_strdup(api_key);
	self->domain = g_strdup(game_domain);
	return self;
}

LfNexusClient *
lf_nexus_client_new_for_config(
	LfConfig        *config,
	LfAssetCatalog  *catalog,
	GError         **error
){
	g_autofree gchar *url = NULL;
	g_autofree gchar *key = NULL;
	LfNexusClient *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_ASSET_CATALOG(catalog), NULL);

	key = lf_nexus_read_api_key(config, NULL, error);
	if (key == NULL)
		return NULL;
	g_object_get(config, "assets-nexus-url", &url, NULL);
	self = lf_nexus_client_new(url != NULL && url[0] != '\0' ? url : LF_NEXUS_DEFAULT_URL, key,
	                           lf_asset_catalog_get_game_domain(catalog));
	memset(key, 0, strlen(key));
	return self;
}

/* the "message" of a JSON error reply, or NULL */
static gchar *
reply_message(GBytes *body)
{
	g_autoptr(JsonParser) parser = NULL;
	JsonNode *root;
	JsonObject *object;
	const gchar *data;
	gsize size;

	if (body == NULL)
		return NULL;
	data = (const gchar *)g_bytes_get_data(body, &size);
	if (size == 0 || size > 64 * 1024)
		return NULL;
	parser = json_parser_new();
	if (!json_parser_load_from_data(parser, data, (gssize)size, NULL))
		return NULL;
	root = json_parser_get_root(parser);
	if (root == NULL || !JSON_NODE_HOLDS_OBJECT(root))
		return NULL;
	object = json_node_get_object(root);
	if (!json_object_has_member(object, "message"))
		return NULL;
	if (!JSON_NODE_HOLDS_VALUE(json_object_get_member(object, "message")) ||
	    json_node_get_value_type(json_object_get_member(object, "message")) != G_TYPE_STRING)
		return NULL;
	return g_strdup(json_object_get_string_member(object, "message"));
}

/*
 * api_get:
 * GET @path (with @query, already escaped, or NULL) on the API with the
 * key headers, parsed as JSON.  @shown names the request in errors: the
 * path only, never the query (an nxm key) or the key.
 */
static JsonNode *
api_get(
	LfNexusClient  *self,
	const gchar    *path,
	const gchar    *query,
	GError        **error
){
	g_autoptr(SoupMessage) message = NULL;
	g_autoptr(GBytes) body = NULL;
	g_autoptr(JsonParser) parser = NULL;
	g_autoptr(GError) local = NULL;
	g_autofree gchar *url = NULL;
	g_autofree gchar *version = NULL;
	SoupMessageHeaders *headers;
	const gchar *data;
	gsize size;
	guint status;

	url = g_strconcat(self->base_url, path, query != NULL ? "?" : NULL, query, NULL);
	message = soup_message_new(SOUP_METHOD_GET, url);
	if (message == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
		            "assets.nexus-url %s is not a usable URL", self->base_url);
		return NULL;
	}
	version = g_strdup(lf_get_version());
	headers = soup_message_get_request_headers(message);
	if (self->api_key != NULL)
		soup_message_headers_append(headers, "apikey", self->api_key);
	soup_message_headers_append(headers, "Application-Name", "librefall");
	soup_message_headers_append(headers, "Application-Version", version);
	soup_message_headers_append(headers, "Accept", "application/json");

	body = soup_session_send_and_read(self->session, message, NULL, &local);
	if (body == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "Nexus Mods: GET %s: %s", path, local->message);
		return NULL;
	}
	status = soup_message_get_status(message);
	if (!SOUP_STATUS_IS_SUCCESSFUL(status)) {
		g_autofree gchar *said = reply_message(body);

		g_set_error(error, LF_ERROR,
		            status == SOUP_STATUS_FORBIDDEN ? LF_ERROR_NOT_ALLOWED :
		            status == SOUP_STATUS_NOT_FOUND ? LF_ERROR_NOT_FOUND : LF_ERROR_FAILED,
		            "Nexus Mods: GET %s: HTTP %u %s%s%s%s", path, status,
		            soup_message_get_reason_phrase(message) != NULL ? soup_message_get_reason_phrase(message) : "",
		            status == SOUP_STATUS_UNAUTHORIZED ? " (the API key was refused)" : "",
		            said != NULL ? ": " : "", said != NULL ? said : "");
		return NULL;
	}

	data = (const gchar *)g_bytes_get_data(body, &size);
	if (size > MAX_JSON_BYTES) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "Nexus Mods: GET %s: the reply is too large", path);
		return NULL;
	}
	parser = json_parser_new();
	if (size == 0 || !json_parser_load_from_data(parser, data, (gssize)size, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "Nexus Mods: GET %s: not JSON (%s)", path,
		            local != NULL ? local->message : "empty reply");
		return NULL;
	}
	if (json_parser_get_root(parser) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "Nexus Mods: GET %s: empty JSON", path);
		return NULL;
	}
	return json_node_copy(json_parser_get_root(parser));
}

/* typed members that tolerate a missing or wrongly typed field */
static const gchar *
member_string(
	JsonObject  *object,
	const gchar *name
){
	JsonNode *node;

	node = json_object_get_member(object, name);
	if (node == NULL || !JSON_NODE_HOLDS_VALUE(node) || json_node_get_value_type(node) != G_TYPE_STRING)
		return NULL;
	return json_node_get_string(node);
}

static gboolean
member_int(
	JsonObject  *object,
	const gchar *name,
	gint64      *out
){
	JsonNode *node;

	node = json_object_get_member(object, name);
	if (node == NULL || !JSON_NODE_HOLDS_VALUE(node) || json_node_get_value_type(node) != G_TYPE_INT64)
		return FALSE;
	*out = json_node_get_int(node);
	return TRUE;
}

static gboolean
member_bool(
	JsonObject  *object,
	const gchar *name
){
	JsonNode *node;

	node = json_object_get_member(object, name);
	if (node == NULL || !JSON_NODE_HOLDS_VALUE(node) || json_node_get_value_type(node) != G_TYPE_BOOLEAN)
		return FALSE;
	return json_node_get_boolean(node);
}

gboolean
lf_nexus_client_validate(
	LfNexusClient  *self,
	gboolean       *premium,
	gchar         **user_name,
	GError        **error
){
	g_autoptr(JsonNode) root = NULL;
	JsonObject *object;

	g_return_val_if_fail(LF_IS_NEXUS_CLIENT(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);
	if (premium != NULL)
		*premium = FALSE;
	if (user_name != NULL)
		*user_name = NULL;

	root = api_get(self, "/v1/users/validate.json", NULL, error);
	if (root == NULL)
		return FALSE;
	if (!JSON_NODE_HOLDS_OBJECT(root)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "Nexus Mods: GET /v1/users/validate.json: not an object");
		return FALSE;
	}
	object = json_node_get_object(root);
	if (premium != NULL)
		*premium = member_bool(object, "is_premium") || member_bool(object, "is_premium?");
	if (user_name != NULL)
		*user_name = g_strdup(member_string(object, "name"));
	return TRUE;
}

GPtrArray *
lf_nexus_client_list_files(
	LfNexusClient  *self,
	guint           nexus_mod,
	GError        **error
){
	g_autoptr(JsonNode) root = NULL;
	g_autofree gchar *path = NULL;
	JsonObject *object;
	JsonNode *files_node;
	JsonArray *files;
	GPtrArray *out;
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_NEXUS_CLIENT(self), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	path = g_strdup_printf("/v1/games/%s/mods/%u/files.json", self->domain, nexus_mod);
	root = api_get(self, path, NULL, error);
	if (root == NULL)
		return NULL;
	files_node = JSON_NODE_HOLDS_OBJECT(root) ?
	             json_object_get_member(json_node_get_object(root), "files") : NULL;
	if (files_node == NULL || !JSON_NODE_HOLDS_ARRAY(files_node)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "Nexus Mods: GET %s: no \"files\" list", path);
		return NULL;
	}
	files = json_node_get_array(files_node);
	n = json_array_get_length(files);
	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_nexus_file_free);
	for (i = 0; i < n; i++) {
		JsonNode *row;
		LfNexusFile *file;
		gint64 number;

		row = json_array_get_element(files, i);
		if (!JSON_NODE_HOLDS_OBJECT(row))
			continue;
		object = json_node_get_object(row);
		/* a row without a usable id cannot be downloaded: skip it */
		if (!member_int(object, "file_id", &number) || number <= 0 || number > G_MAXINT)
			continue;
		file = g_new0(LfNexusFile, 1);
		file->file_id = (guint)number;
		file->name = g_strdup(member_string(object, "name"));
		file->version = g_strdup(member_string(object, "version"));
		file->category = g_strdup(member_string(object, "category_name"));
		file->file_name = g_strdup(member_string(object, "file_name"));
		if (member_int(object, "uploaded_timestamp", &number))
			file->uploaded = number;
		if (member_int(object, "size_in_bytes", &number) && number > 0)
			file->size = (guint64)number;
		else if (member_int(object, "size_kb", &number) && number > 0)
			file->size = (guint64)number * 1024;
		g_ptr_array_add(out, file);
	}
	return out;
}

gchar *
lf_nexus_client_get_download_link(
	LfNexusClient  *self,
	guint           nexus_mod,
	guint           file_id,
	const gchar    *key,
	gint64          expires,
	GError        **error
){
	g_autoptr(JsonNode) root = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *query = NULL;
	JsonArray *links;
	JsonNode *first;
	const gchar *uri;

	g_return_val_if_fail(LF_IS_NEXUS_CLIENT(self), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	path = g_strdup_printf("/v1/games/%s/mods/%u/files/%u/download_link.json", self->domain, nexus_mod, file_id);
	if (key != NULL) {
		g_autofree gchar *escaped = g_uri_escape_string(key, NULL, FALSE);

		query = g_strdup_printf("key=%s&expires=%" G_GINT64_FORMAT, escaped, expires);
	}
	root = api_get(self, path, query, error);
	if (root == NULL)
		return NULL;
	if (!JSON_NODE_HOLDS_ARRAY(root) || json_array_get_length(json_node_get_array(root)) == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "Nexus Mods: GET %s: no download link", path);
		return NULL;
	}
	links = json_node_get_array(root);
	first = json_array_get_element(links, 0);
	uri = JSON_NODE_HOLDS_OBJECT(first) ? member_string(json_node_get_object(first), "URI") : NULL;
	if (uri == NULL || uri[0] == '\0') {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "Nexus Mods: GET %s: the link has no URI", path);
		return NULL;
	}
	return g_strdup(uri);
}

gboolean
lf_nexus_client_download(
	LfNexusClient  *self,
	const gchar    *uri,
	const gchar    *destination,
	guint64         max_bytes,
	GError        **error
){
	g_autoptr(SoupMessage) message = NULL;
	g_autoptr(GInputStream) stream = NULL;
	g_autoptr(GError) local = NULL;
	g_autoptr(GUri) parsed = NULL;
	g_autofree gchar *shown = NULL;
	gchar buffer[64 * 1024];
	guint64 total;
	guint status;
	gint fd;
	gboolean ok;

	g_return_val_if_fail(LF_IS_NEXUS_CLIENT(self), FALSE);
	g_return_val_if_fail(destination != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);
	if (max_bytes == 0)
		max_bytes = LF_ASSET_STORE_MAX_BYTES;

	/* only http(s); the link's query (a signed token) is not shown */
	parsed = g_uri_parse(uri != NULL ? uri : "", G_URI_FLAGS_NONE, NULL);
	if (parsed == NULL || (g_ascii_strcasecmp(g_uri_get_scheme(parsed), "https") != 0 &&
	                       g_ascii_strcasecmp(g_uri_get_scheme(parsed), "http") != 0)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "the download link is not an http(s) URL");
		return FALSE;
	}
	shown = g_strdup_printf("%s%s", g_uri_get_host(parsed) != NULL ? g_uri_get_host(parsed) : "",
	                        g_uri_get_path(parsed));

	message = soup_message_new(SOUP_METHOD_GET, uri);
	if (message == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "the download link %s is not usable", shown);
		return FALSE;
	}
	/* no apikey header: the CDN is not the API */
	stream = soup_session_send(self->session, message, NULL, &local);
	if (stream == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "download %s: %s", shown, local->message);
		return FALSE;
	}
	status = soup_message_get_status(message);
	if (!SOUP_STATUS_IS_SUCCESSFUL(status)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "download %s: HTTP %u %s", shown, status,
		            soup_message_get_reason_phrase(message) != NULL ? soup_message_get_reason_phrase(message) : "");
		return FALSE;
	}

	fd = open(destination, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
	if (fd < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", destination, g_strerror(errno));
		return FALSE;
	}
	total = 0;
	ok = TRUE;
	while (ok) {
		gssize got;
		gssize off;

		got = g_input_stream_read(stream, buffer, sizeof buffer, NULL, &local);
		if (got == 0)
			break;
		if (got < 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_IO, "download %s: %s", shown, local->message);
			ok = FALSE;
			break;
		}
		total += (guint64)got;
		if (total > max_bytes) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "download %s: larger than %" G_GUINT64_FORMAT " bytes", shown, max_bytes);
			ok = FALSE;
			break;
		}
		for (off = 0; off < got;) {
			gssize written;

			written = write(fd, buffer + off, (gsize)(got - off));
			if (written < 0) {
				if (errno == EINTR)
					continue;
				g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", destination, g_strerror(errno));
				ok = FALSE;
				break;
			}
			off += written;
		}
	}
	if (close(fd) != 0 && ok) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", destination, g_strerror(errno));
		ok = FALSE;
	}
	g_input_stream_close(stream, NULL, NULL);
	if (!ok)
		g_unlink(destination);
	return ok;
}

/* ------------------------------------------------------------------ */
/* Fetching a pack                                                     */
/* ------------------------------------------------------------------ */

/* a download's file name: the archive's base name, never hidden or a path */
static gchar *
safe_file_name(
	const gchar *file_name,
	const gchar *id
){
	g_autofree gchar *base = NULL;

	if (file_name != NULL && file_name[0] != '\0') {
		base = g_path_get_basename(file_name);
		if (base[0] != '.' && strchr(base, '/') == NULL && strchr(base, '\\') == NULL)
			return g_steal_pointer(&base);
	}
	return g_strdup_printf("%s.archive", id);
}

/* downloads @link into a private directory under the store and installs it */
static LfAssetManifest *
download_and_install(
	LfNexusClient  *self,
	LfAssetStore   *store,
	const gchar    *id,
	const gchar    *link,
	guint           nexus_mod,
	guint           file_id,
	const gchar    *file_name,
	const gchar    *version,
	GError        **error
){
	g_autofree gchar *template = NULL;
	g_autofree gchar *workdir = NULL;
	g_autofree gchar *name = NULL;
	g_autofree gchar *archive = NULL;
	LfAssetManifest *manifest;

	if (!lf_asset_store_can_extract()) {
		/* the store's own error names the package; nothing is downloaded */
		return lf_asset_store_install_archive(store, id, file_name != NULL ? file_name : id, nexus_mod,
		                                      file_id, file_name, version, error);
	}
	if (g_mkdir_with_parents(lf_asset_store_get_dir(store), 0755) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", lf_asset_store_get_dir(store), g_strerror(errno));
		return NULL;
	}
	template = g_strdup_printf(".download-%s-XXXXXX", id);
	workdir = g_build_filename(lf_asset_store_get_dir(store), template, NULL);
	if (g_mkdtemp_full(workdir, 0700) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", lf_asset_store_get_dir(store), g_strerror(errno));
		return NULL;
	}
	name = safe_file_name(file_name, id);
	archive = g_build_filename(workdir, name, NULL);

	manifest = NULL;
	if (lf_nexus_client_download(self, link, archive, 0, error))
		manifest = lf_asset_store_install_archive(store, id, archive, nexus_mod, file_id, name, version, error);
	g_unlink(archive);
	g_rmdir(workdir);
	return manifest;
}

LfAssetManifest *
lf_nexus_client_fetch_pack(
	LfNexusClient  *self,
	LfAssetStore   *store,
	LfAssetPack    *pack,
	gboolean        premium,
	gboolean       *up_to_date,
	GError        **error
){
	g_autoptr(GPtrArray) files = NULL;
	g_autoptr(LfAssetManifest) installed = NULL;
	g_autofree gchar *link = NULL;
	LfNexusFile *file;
	const gchar *id;

	g_return_val_if_fail(LF_IS_NEXUS_CLIENT(self), NULL);
	g_return_val_if_fail(LF_IS_ASSET_STORE(store), NULL);
	g_return_val_if_fail(LF_IS_ASSET_PACK(pack), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);
	if (up_to_date != NULL)
		*up_to_date = FALSE;

	id = lf_asset_pack_get_id(pack);
	files = lf_nexus_client_list_files(self, lf_asset_pack_get_nexus_mod(pack), error);
	if (files == NULL)
		return NULL;
	file = lf_nexus_pick_file(pack, files);
	if (file == NULL) {
		g_autofree gchar *url = lf_asset_pack_files_url(pack, 0);

		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s: no main file on %s matches the catalogue; download it by hand and "
		            "run librefall --install-asset FILE --asset-pack %s",
		            lf_asset_pack_get_name(pack), url, id);
		return NULL;
	}

	installed = lf_asset_store_get_manifest(store, id);
	if (installed != NULL && installed->file_id == file->file_id) {
		if (up_to_date != NULL)
			*up_to_date = TRUE;
		return g_steal_pointer(&installed);
	}

	if (!premium) {
		g_autofree gchar *url = lf_asset_pack_files_url(pack, file->file_id);

		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "%s: a free Nexus Mods account cannot download through the API; open %s, "
		            "then run librefall --install-asset with the downloaded archive (or with the "
		            "page's \"Mod Manager Download\" nxm:// link)",
		            lf_asset_pack_get_name(pack), url);
		return NULL;
	}

	link = lf_nexus_client_get_download_link(self, lf_asset_pack_get_nexus_mod(pack), file->file_id,
	                                         NULL, 0, error);
	if (link == NULL)
		return NULL;
	return download_and_install(self, store, id, link, lf_asset_pack_get_nexus_mod(pack), file->file_id,
	                            file->file_name, file->version, error);
}

LfAssetManifest *
lf_nexus_client_install_nxm(
	LfNexusClient   *self,
	LfAssetStore    *store,
	LfAssetCatalog  *catalog,
	const gchar     *uri,
	const gchar     *pack_id,
	GError         **error
){
	g_autoptr(GPtrArray) files = NULL;
	g_autofree gchar *key = NULL;
	g_autofree gchar *link = NULL;
	LfAssetPack *pack;
	const gchar *file_name;
	const gchar *version;
	gint64 expires;
	guint nexus_mod;
	guint file_id;
	guint i;

	g_return_val_if_fail(LF_IS_NEXUS_CLIENT(self), NULL);
	g_return_val_if_fail(LF_IS_ASSET_STORE(store), NULL);
	g_return_val_if_fail(LF_IS_ASSET_CATALOG(catalog), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (!lf_nexus_parse_nxm(uri, self->domain, &nexus_mod, &file_id, &key, &expires, error))
		return NULL;
	if (pack_id != NULL) {
		pack = lf_asset_catalog_lookup(catalog, pack_id);
		if (pack == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "unknown asset pack \"%s\"", pack_id);
			return NULL;
		}
	} else {
		pack = lf_asset_catalog_lookup_mod(catalog, nexus_mod);
		if (pack == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
			            "Nexus page %u is not a catalogue pack; name one with --asset-pack ID", nexus_mod);
			return NULL;
		}
	}

	/* the file's name and version for the manifest (best effort) */
	file_name = NULL;
	version = NULL;
	files = lf_nexus_client_list_files(self, nexus_mod, error);
	if (files == NULL)
		return NULL;
	for (i = 0; i < files->len; i++) {
		LfNexusFile *file;

		file = (LfNexusFile *)g_ptr_array_index(files, i);
		if (file->file_id == file_id) {
			file_name = file->file_name;
			version = file->version;
			break;
		}
	}

	link = lf_nexus_client_get_download_link(self, nexus_mod, file_id, key, expires, error);
	if (link == NULL)
		return NULL;
	return download_and_install(self, store, lf_asset_pack_get_id(pack), link, nexus_mod, file_id,
	                            file_name, version, error);
}
