#ifndef FES_PACK_OUTPUT_H
#define FES_PACK_OUTPUT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * An output file. Until output_close() succeeds, all data is in a temporary file in the same
 * directory, so that errors never damage an existing file. Devices and pipes are written directly.
 */
typedef struct output {
    FILE* file;
    const char* name; /* For messages. */
    char* target;     /* NULL if there is no temporary file. */
    char* temporary;
    char error[1024]; /* Why a function returned false. */
} output_t;

/*
 * On failure returns false and describes it in `error`; nothing is left to close. Also fails if
 * `path` is one of the `inputs`, by whatever name. Null inputs are ignored. A null `path` means the
 * standard output.
 */
bool output_open(output_t* out, const char* path, const char* const* inputs, size_t input_count);

/*
 * Replaces the target if `ok` and everything has been written; deletes the temporary file otherwise.
 * Returns whether the output is complete. If writing failed, `error` says why.
 */
bool output_close(output_t* out, bool ok);

#ifdef __cplusplus
}
#endif

#endif /* FES_PACK_OUTPUT_H */
