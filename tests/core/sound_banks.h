#ifndef FES_TEST_SOUND_BANKS_H
#define FES_TEST_SOUND_BANKS_H

/* Sound banks for tests of the sound driver. The caller frees them with bytes_free(). */

#include "test_util.h"

typedef struct stream {
    const uint8_t* data;
    size_t size;
} stream_t;
#define STREAM(...) {(const uint8_t[]){__VA_ARGS__}, sizeof((const uint8_t[]){__VA_ARGS__})}

typedef struct sound {
    uint32_t mask;
    stream_t streams[5]; /* One per set bit. */
} sound_t;

/* `magic` is "FSFX" or "FBGM". */
bytes_t make_bank(const char* magic, const sound_t* sounds, size_t count);

bytes_t test_bgm(void);
bytes_t test_sfx(void);

#endif /* FES_TEST_SOUND_BANKS_H */
