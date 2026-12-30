#include "sound_banks.h"

bytes_t make_bank(const char* magic, const sound_t* sounds, size_t count) {
    bytes_t bank = {NULL, 0U, 0U};
    bytes_add(&bank, magic, 4U);
    bytes_u8(&bank, FES_SOUND_VERSION);
    bytes_u8(&bank, 0U);
    REQUIRE(count <= FES_SOUND_MAX_ENTRIES);
    bytes_u8(&bank, (uint32_t)count & 0xFFU);
    bytes_u8(&bank, (uint32_t)count >> 8U);
    size_t entry = 8U + 4U * count;
    for (size_t i = 0U; i < count; ++i) {
        bytes_u32le(&bank, (uint32_t)entry);
        entry += 4U;
        for (uint32_t ch = 0U, n = 0U; ch < 5U; ++ch) {
            if ((sounds[i].mask & (1U << ch)) != 0U) {
                entry += 4U + sounds[i].streams[n++].size;
            }
        }
    }
    for (size_t i = 0U; i < count; ++i) {
        bytes_u32le(&bank, sounds[i].mask);
        size_t channels = 0U;
        for (uint32_t ch = 0U; ch < 5U; ++ch) {
            channels += (sounds[i].mask >> ch) & 1U;
        }
        size_t at = bank.size + 4U * channels;
        for (size_t n = 0U; n < channels; ++n) {
            bytes_u32le(&bank, (uint32_t)at);
            at += sounds[i].streams[n].size;
        }
        for (size_t n = 0U; n < channels; ++n) {
            bytes_add(&bank, sounds[i].streams[n].data, sounds[i].streams[n].size);
        }
    }
    return bank;
}

bytes_t test_bgm(void) {
    /* Song 0: A4 and A5 on pulse 1, 20 frames each, over a long A3 on the triangle, looped.
     * Song 1: pulse 2 only, once: an intro and a loop section.
     * Song 2: a long A4 on pulse 1. */
    const sound_t songs[] = {
        {0x05U,
         {STREAM(FES_SOUND_OP_LENGTH, 20, 69, 81, FES_SOUND_OP_END),
          STREAM(FES_SOUND_OP_LENGTH, 40, 57, FES_SOUND_OP_END)}},
        {0x02U, {STREAM(FES_SOUND_OP_LENGTH, 5, 60, FES_SOUND_OP_LOOP, 72, FES_SOUND_OP_END)}},
        {0x01U, {STREAM(FES_SOUND_OP_LENGTH, 200, 69, FES_SOUND_OP_END)}},
    };
    return make_bank("FBGM", songs, 3U);
}

bytes_t test_sfx(void) {
    const sound_t sounds[] = {
        /* 0: pulse 1, 10 frames of A6. */
        {0x01U, {STREAM(FES_SOUND_OP_LENGTH, 10, 93, FES_SOUND_OP_END)}},
        /* 1: pulse 1, 5 frames, for the priority tests. */
        {0x01U, {STREAM(FES_SOUND_OP_DUTY, 0, FES_SOUND_OP_LENGTH, 5, 45, FES_SOUND_OP_END)}},
        /* 2: loops until it is stopped. */
        {0x02U, {STREAM(FES_SOUND_OP_LOOP, FES_SOUND_OP_LENGTH, 3, 69, FES_SOUND_OP_REST,
                        FES_SOUND_OP_END)}},
        /* 3: every channel and every command. */
        {0x1FU,
         {STREAM(FES_SOUND_OP_VOLUME, 0x4, FES_SOUND_OP_DUTY, 3, FES_SOUND_OP_SWEEP, 0x9A,
                 FES_SOUND_OP_LENGTH, 4, 60, FES_SOUND_OP_PERIOD, 0x00, 0x02, FES_SOUND_OP_HOLD, 4,
                 FES_SOUND_OP_END),
          STREAM(FES_SOUND_OP_LENGTH, 8, 64, FES_SOUND_OP_END),
          STREAM(FES_SOUND_OP_LENGTH, 8, 67, FES_SOUND_OP_END),
          STREAM(FES_SOUND_OP_LENGTH, 8, 0x14, FES_SOUND_OP_END),
          STREAM(FES_SOUND_OP_SAMPLE, 1, 2, FES_SOUND_OP_LENGTH, 8, 15, FES_SOUND_OP_END)}},
        /* 4: loops without waiting; must end instead of hanging. */
        {0x02U, {STREAM(FES_SOUND_OP_LOOP, FES_SOUND_OP_DUTY, 1, FES_SOUND_OP_END)}},
    };
    return make_bank("FSFX", sounds, 5U);
}
