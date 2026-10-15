/*
 * lf-dump-book.c - lf-dump: show a BOOKS/BOK*.TXT header and pages
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One lf-dump subcommand; registered in tools/lf-dump.h
 * (LF_DUMP_COMMANDS).  Prints the header and a token summary per page;
 * --record N prints the tokens of page N.
 */

#include "lf-dump.h"

static void
print_tokens(GPtrArray *tokens)
{
	guint i;

	for (i = 0; i < tokens->len; i++) {
		const LfTextToken *t;

		t = (const LfTextToken *)g_ptr_array_index(tokens, i);
		if (t->type == LF_TEXT_TOKEN_TEXT)
			g_print("%s", t->text);
		else if (t->type == LF_TEXT_TOKEN_NEW_LINE)
			g_print("\n");
		else
			g_print("<%s %d>", lf_enum_to_nick(LF_TYPE_TEXT_TOKEN_TYPE, (gint)t->type), t->x);
	}
	g_print("\n");
}

gint
lf_dump_cmd_book(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(LfBookFile) book = NULL;
	g_autoptr(GError) error = NULL;
	guint p;

	book = lf_book_file_new_from_file(path, &error);
	if (book == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}

	g_print("title:   %s\nauthor:  %s\nnaughty: %s\nprice:   %u (header %u)\npages:   %u\n",
	        lf_book_file_get_title(book), lf_book_file_get_author(book),
	        lf_book_file_is_naughty(book) ? "yes" : "no", lf_book_file_get_price(book),
	        lf_book_file_get_raw_price(book), lf_book_file_get_page_count(book));
	for (p = 0; p < lf_book_file_get_page_count(book); p++) {
		g_autoptr(GPtrArray) tokens = NULL;
		g_autoptr(GError) page_error = NULL;

		if (opts->record >= 0 && (guint)opts->record != p)
			continue;
		tokens = lf_book_file_get_page_tokens(book, p, &page_error);
		if (tokens == NULL) {
			g_printerr("lf-dump: page %u: %s\n", p, page_error->message);
			return LF_DUMP_EXIT_ERROR;
		}
		g_print("page %3u  offset %6u  %u tokens\n", p, lf_book_file_get_page_offset(book, p),
		        tokens->len);
		if (opts->record >= 0)
			print_tokens(tokens);
	}
	return LF_DUMP_EXIT_OK;
}
