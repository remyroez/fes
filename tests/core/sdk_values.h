#ifndef FES_TEST_SDK_VALUES_H
#define FES_TEST_SDK_VALUES_H

#include <stddef.h>

/*
 * sdk/c/fes.h and the host headers define the same names and cannot be included together, so
 * sdk_values.c exports the SDK's constants for test_sdk.c to compare.
 */
typedef struct sdk_value {
    const char* name;
    long value;
} sdk_value_t;

extern const sdk_value_t sdk_values[];
extern const size_t sdk_value_count;

#endif /* FES_TEST_SDK_VALUES_H */
