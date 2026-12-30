#ifndef FES_PACK_EMBED_H
#define FES_PACK_EMBED_H

#include "buffer.h"
#include "names.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Returns the source code of an array called `name` with the bytes of `input`, as an owned buffer
 * without a terminating null. On failure returns {NULL, 0} and points `error` to a static text that
 * continues a sentence starting with the name, such as "is a reserved word".
 */
buffer_t embed_source(language_t language, const char* name, buffer_t input, const char** error);

#ifdef __cplusplus
}
#endif

#endif /* FES_PACK_EMBED_H */
