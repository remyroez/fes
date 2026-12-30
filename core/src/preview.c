#include "internal.h"

#include <stdlib.h>

struct fes_sound_preview {
    mojo8_context_t* mojo;
    fes_audio_t audio;
};

fes_status_t fes_sound_preview_create(fes_sound_preview_t** out_preview) {
    if (out_preview == NULL) {
        return FES_ERR_INVALID_ARG;
    }
    *out_preview = NULL;
    fes_sound_preview_t* preview = (fes_sound_preview_t*)calloc(1U, sizeof(*preview));
    if (preview == NULL) {
        return FES_ERR_OUT_OF_MEMORY;
    }
    const mojo8_config_t config = fes_mojo8_config(NULL);
    const fes_status_t status = fes_status_from_mojo8(mojo8_create(&config, &preview->mojo));
    if (status != FES_OK) {
        free(preview);
        return status;
    }
    preview->audio.mojo = preview->mojo;
    *out_preview = preview;
    return FES_OK;
}

void fes_sound_preview_destroy(fes_sound_preview_t* preview) {
    if (preview != NULL) {
        mojo8_destroy(preview->mojo);
        free(preview);
    }
}

fes_status_t fes_sound_preview_load_sfx(
    fes_sound_preview_t* preview,
    const void* data,
    size_t size
) {
    return preview == NULL ? FES_ERR_INVALID_ARG
                           : fes_audio_load_bank(
                                 &preview->audio, FES_SOUND_SFX, (const uint8_t*)data, size
                             );
}

fes_status_t fes_sound_preview_load_bgm(
    fes_sound_preview_t* preview,
    const void* data,
    size_t size
) {
    return preview == NULL ? FES_ERR_INVALID_ARG
                           : fes_audio_load_bank(
                                 &preview->audio, FES_SOUND_BGM, (const uint8_t*)data, size
                             );
}

fes_status_t fes_sound_preview_set_dmc_memory(
    fes_sound_preview_t* preview,
    const void* data,
    size_t size
) {
    if (preview == NULL || (data == NULL && size > 0U)) {
        return FES_ERR_INVALID_ARG;
    }
    if (size > FES_DMC_MEMORY_BYTES) {
        return FES_ERR_OUT_OF_RANGE;
    }
    uint8_t memory[FES_DMC_MEMORY_BYTES] = {0U};
    if (size > 0U) {
        memcpy(memory, data, size);
    }
    return fes_audio_write_dmc(&preview->audio, 0, memory, sizeof(memory));
}

fes_status_t fes_sound_preview_play_sfx(
    fes_sound_preview_t* preview,
    uint32_t sfx_id,
    uint8_t priority
) {
    if (preview == NULL) {
        return FES_ERR_INVALID_ARG;
    }
    return sfx_id > (uint32_t)INT32_MAX
               ? FES_ERR_OUT_OF_RANGE
               : fes_audio_play_sfx(&preview->audio, (int32_t)sfx_id, priority);
}

fes_status_t fes_sound_preview_play_bgm(fes_sound_preview_t* preview, uint32_t song_id, bool loop) {
    if (preview == NULL) {
        return FES_ERR_INVALID_ARG;
    }
    return song_id > (uint32_t)INT32_MAX
               ? FES_ERR_OUT_OF_RANGE
               : fes_audio_play_bgm(&preview->audio, (int32_t)song_id, loop);
}

void fes_sound_preview_stop(fes_sound_preview_t* preview) {
    if (preview != NULL) {
        (void)fes_audio_stop_sfx(&preview->audio, -1);
        fes_audio_stop_bgm(&preview->audio);
    }
}

bool fes_sound_preview_is_playing(const fes_sound_preview_t* preview) {
    if (preview == NULL) {
        return false;
    }
    bool playing = preview->audio.bgm.active;
    for (size_t i = 0U; i < FES_SFX_VOICE_COUNT; ++i) {
        playing = playing || preview->audio.sfx[i].active;
    }
    return playing;
}

fes_status_t fes_sound_preview_step_pcm(
    fes_sound_preview_t* preview,
    int16_t out_pcm[FES_SOUND_PREVIEW_SAMPLES]
) {
    if (preview == NULL || out_pcm == NULL) {
        return FES_ERR_INVALID_ARG;
    }
    /* The order of fes_step_frame(). */
    fes_audio_tick(&preview->audio);
    const fes_status_t status = fes_status_from_mojo8(mojo8_step_frame(preview->mojo));
    return status != FES_OK ? status
                            : fes_status_from_mojo8(mojo8_audio_render(
                                  preview->mojo, out_pcm, FES_AUDIO_FRAMES_PER_STEP
                              ));
}
