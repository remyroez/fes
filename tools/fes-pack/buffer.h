#ifndef FES_PACK_BUFFER_H
#define FES_PACK_BUFFER_H

#include <stddef.h>
#include <stdint.h>

typedef struct buffer {
    uint8_t* data;
    size_t size;
} buffer_t;

#endif /* FES_PACK_BUFFER_H */
