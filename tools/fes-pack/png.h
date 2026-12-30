#ifndef FES_PACK_PNG_H
#define FES_PACK_PNG_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t* data;
    size_t size;
} buffer_t;

/* Returns an owned buffer, or {NULL, 0} on failure. NULL cover selects the built-in label. */
buffer_t pack_png(buffer_t wasm, buffer_t cover);

/* Returns a borrowed view after successful fes_cart_inspect on a PNG. */
buffer_t unpack_png(buffer_t png);

#endif
