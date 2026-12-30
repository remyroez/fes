#ifndef FES_PACK_OUTPUT_H
#define FES_PACK_OUTPUT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

/*
 * An output file. Until output_close() succeeds, all data is in a temporary file in the same
 * directory, so that errors never damage an existing file. Devices and pipes are written directly.
 */
typedef struct output {
    FILE* file;
    const char* name; /* For messages. */
    char* target;     /* NULL if there is no temporary file. */
    char* temporary;
} output_t;

/*
 * Prints a message and returns false on failure, also if `path` is one of the `inputs`, by whatever
 * name. Null inputs are ignored. A null `path` means the standard output.
 */
bool output_open(output_t* out, const char* path, const char* const* inputs, size_t input_count);

/*
 * Replaces the target if `ok` and everything has been written; deletes the temporary file otherwise.
 * Returns whether the output is complete, after printing a message if writing failed.
 */
bool output_close(output_t* out, bool ok);

#endif /* FES_PACK_OUTPUT_H */
