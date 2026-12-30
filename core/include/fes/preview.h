#ifndef FES_PREVIEW_H
#define FES_PREVIEW_H

#include "fes/types.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Plays sound banks (fes/assets.h) without a console or a cartridge, for sound editors. It runs the
 * console's own sound driver on an APU of its own, so a sound comes out exactly as in a game:
 *
 *     fes_sound_preview_load_sfx(preview, bank, size);
 *     fes_sound_preview_play_sfx(preview, 0, 0);
 *     60 times per second: fes_sound_preview_step_pcm(preview, pcm);
 *
 * Previews are independent of consoles and of each other. Each may be used from any thread, but
 * only from one at a time. Functions that return a status fail with FES_ERR_INVALID_ARG if a pointer
 * is NULL, and change nothing when they fail.
 */
typedef struct fes_sound_preview fes_sound_preview_t;

/* Samples written by fes_sound_preview_step_pcm(). */
#define FES_SOUND_PREVIEW_SAMPLES (FES_AUDIO_FRAMES_PER_STEP * FES_AUDIO_OUTPUT_CHANNELS)

fes_status_t fes_sound_preview_create(fes_sound_preview_t** out_preview);
/* `preview` may be NULL. */
void fes_sound_preview_destroy(fes_sound_preview_t* preview);

/*
 * Copies a bank and stops what plays from the old one of the same kind. Fails like
 * fes_sound_bank_validate().
 */
fes_status_t fes_sound_preview_load_sfx(
    fes_sound_preview_t* preview,
    const void* data,
    size_t size
);
fes_status_t fes_sound_preview_load_bgm(
    fes_sound_preview_t* preview,
    const void* data,
    size_t size
);

/*
 * Replaces the whole DMC sample RAM. Bytes after `size` become 0. FES_ERR_OUT_OF_RANGE if `size` is
 * above FES_DMC_MEMORY_BYTES. `data` may be NULL if `size` is 0.
 */
fes_status_t fes_sound_preview_set_dmc_memory(
    fes_sound_preview_t* preview,
    const void* data,
    size_t size
);

/*
 * Like fes_sfx_play() and fes_bgm_play() of the cartridge API: sound effects borrow their channels
 * from the song, by priority. FES_ERR_OUT_OF_RANGE if the loaded bank has no such entry.
 */
fes_status_t fes_sound_preview_play_sfx(
    fes_sound_preview_t* preview,
    uint32_t sfx_id,
    uint8_t priority
);
fes_status_t fes_sound_preview_play_bgm(fes_sound_preview_t* preview, uint32_t song_id, bool loop);

/* Stops all sound effects and the song. The next step is silent but for the output filter's decay. */
void fes_sound_preview_stop(fes_sound_preview_t* preview);

/* Whether a sound effect or the song has not ended yet, as of the last step. */
bool fes_sound_preview_is_playing(const fes_sound_preview_t* preview);

/*
 * Runs the driver for 1/60 s and writes FES_AUDIO_FRAMES_PER_STEP frames of interleaved stereo.
 */
fes_status_t fes_sound_preview_step_pcm(
    fes_sound_preview_t* preview,
    int16_t out_pcm[FES_SOUND_PREVIEW_SAMPLES]
);

#ifdef __cplusplus
}
#endif

#endif /* FES_PREVIEW_H */
