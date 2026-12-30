#ifndef FES_PACK_NAMES_H
#define FES_PACK_NAMES_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum language { LANG_C, LANG_CPP, LANG_RUST, LANG_ZIG } language_t;

/* `text` may be NULL. */
bool language_from_text(const char* text, language_t* out);

/*
 * Returns NULL if generated code of `language` can define `name`, or else the reason why not:
 * keywords, identifiers reserved for the implementation, and names that the included standard
 * headers define. `name` may be NULL.
 */
const char* name_problem(language_t language, const char* name);

#ifdef __cplusplus
}
#endif

#endif /* FES_PACK_NAMES_H */
