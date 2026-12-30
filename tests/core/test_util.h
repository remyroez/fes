#ifndef FES_TEST_UTIL_H
#define FES_TEST_UTIL_H

#include <fes/fes.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- Checks: they report a failure and continue ---- */

extern int test_failures;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            ++test_failures;                                                      \
            fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #condition); \
        }                                                                         \
    } while (0)

#define CHECK_INT(actual, expected)                                                             \
    do {                                                                                        \
        const long long check_actual = (long long)(actual);                                     \
        const long long check_expected = (long long)(expected);                                 \
        if (check_actual != check_expected) {                                                   \
            ++test_failures;                                                                    \
            fprintf(                                                                            \
                stderr, "%s:%d: %s is %lld, expected %lld (%s)\n", __FILE__, __LINE__, #actual, \
                check_actual, check_expected, #expected                                         \
            );                                                                                  \
        }                                                                                       \
    } while (0)

/* For conditions without which the rest of the test makes no sense. */
#define REQUIRE(condition)                                                          \
    do {                                                                            \
        if (!(condition)) {                                                         \
            fprintf(stderr, "%s:%d: REQUIRE(%s)\n", __FILE__, __LINE__, #condition); \
            exit(1);                                                                \
        }                                                                           \
    } while (0)

#define RUN(test)                                        \
    do {                                                 \
        const int run_before = test_failures;            \
        test();                                          \
        printf("%s %s\n", test_failures == run_before ? "ok  " : "FAIL", #test); \
    } while (0)

int test_finish(void);

/* ---- Byte buffer ---- */

typedef struct bytes {
    uint8_t* data;
    size_t size;
    size_t capacity;
} bytes_t;

void bytes_add(bytes_t* b, const void* data, size_t size);
void bytes_u8(bytes_t* b, uint32_t value);
void bytes_u32le(bytes_t* b, uint32_t value);
void bytes_u32be(bytes_t* b, uint32_t value);
void bytes_leb(bytes_t* b, uint32_t value);
void bytes_sleb(bytes_t* b, int32_t value);
void bytes_free(bytes_t* b);

/* ---- WebAssembly module builder ---- */

/*
 * Assembles cartridges without a compiler, so that tests control every byte. Functions are written
 * one after the other between wb_func() and wb_end(). A new builder has one exported page of memory.
 */

#define WB_MAX_IMPORTS 96U
#define WB_MAX_FUNCS 16U
#define WB_SECTIONS 13U
#define WB_RESULTS 0xF000U /* wb_api() stores results from this address on. */

typedef struct wb_import {
    const char* module;
    const char* name;
    const char* signature;
} wb_import_t;

typedef struct wb_func {
    const char* export_name; /* NULL: not exported. */
    const char* signature;
    bytes_t code;
} wb_func_t;

typedef struct wb {
    uint32_t min_pages;
    uint32_t max_pages; /* 0: none declared. */
    const char* memory_export; /* "memory"; NULL: not exported. */
    bool import_memory;
    int start; /* Defined function run by the start section; -1: none. */
    uint32_t table_elements; /* 0: no table. */
    wb_import_t imports[WB_MAX_IMPORTS];
    size_t import_count;
    wb_func_t funcs[WB_MAX_FUNCS];
    size_t func_count;
    uint32_t global_count; /* Mutable i32 globals, initially 0. */
    uint32_t data_count;
    bytes_t data;
    bytes_t custom; /* Complete custom sections, put at the end. */
    uint32_t result_count;
    /* Bodies that replace what is generated for a section id, or add that section. */
    bytes_t raw[WB_SECTIONS];
} wb_t;

void wb_init(wb_t* b);
void wb_free(wb_t* b);
/* Signatures look like "(ii)i"; I stands for i64. Returns the index among defined functions. */
int wb_func(wb_t* b, const char* export_name, const char* signature);
void wb_end(wb_t* b);
/* Adds an empty function. */
void wb_empty(wb_t* b, const char* export_name);
void wb_op(wb_t* b, uint32_t opcode);
void wb_const(wb_t* b, int32_t value);
/* Imports `name` from "fes" on first use, with the signature of docs/spec.md. */
void wb_call(wb_t* b, const char* name);
void wb_import(wb_t* b, const char* module, const char* name, const char* signature);
void wb_local_get(wb_t* b, uint32_t index);
void wb_global_get(wb_t* b, uint32_t index);
void wb_global_set(wb_t* b, uint32_t index);
void wb_load(wb_t* b);  /* i32.load */
void wb_store(wb_t* b); /* i32.store */
/* counter at `address` += 1 */
void wb_increment(wb_t* b, uint32_t address);
/* Begins a block that only runs in the update call number `frame` (0-based). End with wb_op(). */
void wb_if_frame(wb_t* b, int32_t frame);
#define WB_END 0x0BU
#define WB_UNREACHABLE 0x00U
#define WB_DROP 0x1AU

/* Calls an API function with constants and stores its i32 result. Returns the result's slot. */
uint32_t wb_api(wb_t* b, const char* name, size_t arg_count, ...);
#define WB_ARG_COUNT_(a1, a2, a3, a4, a5, a6, a7, n, ...) n
#define WB_ARG_COUNT(...) WB_ARG_COUNT_(__VA_ARGS__, 6U, 5U, 4U, 3U, 2U, 1U, 0U, 0U)
#define API0(b, name) wb_api(b, name, 0U)
#define API(b, name, ...) wb_api(b, name, WB_ARG_COUNT(0, __VA_ARGS__), __VA_ARGS__)

void wb_data(wb_t* b, uint32_t address, const void* data, size_t size);
void wb_custom(wb_t* b, const char* name, const void* data, size_t size);
bytes_t wb_build(const wb_t* b);

typedef struct api_entry {
    const char* name;
    const char* signature;
} api_entry_t;
/* Every function of the "fes" module, copied from docs/spec.md section 4 by hand. */
extern const api_entry_t api_table[];
extern const size_t api_count;

/* ---- Consoles ---- */

fes_console_t* console_new(bool dev_mode);
/* Builds and loads the cartridge, which must succeed, then frees the builder. */
void console_load(fes_console_t* console, wb_t* b);
fes_status_t console_try_load(fes_console_t* console, wb_t* b);
void console_step(fes_console_t* console, uint32_t frames);
int32_t peek(const fes_console_t* console, uint32_t address);
int32_t result(const fes_console_t* console, uint32_t slot);

uint64_t hash_bytes(uint64_t hash, const void* data, size_t size);
#define HASH_START UINT64_C(0xCBF29CE484222325)
/* Of the framebuffer and PCM. */
uint64_t hash_output(const fes_console_t* console);

/* Largest absolute difference between PCM samples of the last frame: 0 means silence. */
int32_t pcm_swing(const fes_console_t* console);

bytes_t read_file(const char* path);
uint32_t test_random(uint32_t* state);

#endif /* FES_TEST_UTIL_H */
