/* What page.js offers to C++. Strings are UTF-8; those that are returned must be passed to free(). */
#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- The page ---- */

/* The program runs: hides "Loading...". */
void fes_page_ready(void);
/* The program has ended because of an error, which the page shows instead. From now on, the page also
 * shows what fes_page_take_error() would have returned. */
void fes_page_fail(const char* message);
/* The next problem of the storage or the file picker, or NULL. */
char* fes_page_take_error(void);
/* The next piece of good news from the storage, or NULL. */
char* fes_page_take_notice(void);
/* Adds a button that starts a cartridge. */
void fes_page_add_demo(const char* title, const char* path);
/* Blocks until the user has answered. True only if the user has typed `word`. */
bool fes_page_ask_to_type(const char* question, const char* word);

/* ---- Storage (IndexedDB) ---- */

/* Calls done() later, exactly once, with "" or the reason why nothing will survive the page. The other
 * functions work from then on, in either case. */
void fes_store_open(void (*done)(const char* error));
/* -1 if there is no such item. */
int fes_store_size(const char* name);
/* When it was written, in milliseconds since 1970, or -1. */
double fes_store_time(const char* name);
/* The item must exist and have at least `size` bytes. */
void fes_store_read(const char* name, void* to, size_t size);
/* False if there is not enough memory. Problems with the database arrive in fes_page_take_error(), and
 * page.js keeps trying. */
bool fes_store_write(const char* name, const void* from, size_t size);

/* ---- File picker ---- */

void fes_picker_show(void);
/* Until the user has cancelled, or until fes_picker_take_path() has delivered the file. */
bool fes_picker_is_open(void);
/* The next cartridge that the user has chosen or dropped, or NULL. If it is below /cartridges, it is a
 * copy in a directory of its own, and the caller must delete both. */
char* fes_picker_take_path(void);

#ifdef __cplusplus
}
#endif
