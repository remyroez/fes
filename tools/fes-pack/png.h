#ifndef FES_PACK_PNG_H
#define FES_PACK_PNG_H

#include "buffer.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Returns an owned buffer, or {NULL, 0} on failure, with a static text in `error`. NULL cover selects
 * the built-in label.
 */
buffer_t pack_png(buffer_t wasm, buffer_t cover, const char** error);

/* Returns a borrowed view after successful fes_cart_inspect on a PNG. */
buffer_t unpack_png(buffer_t png);

#ifdef __cplusplus
}
#endif

#endif /* FES_PACK_PNG_H */
