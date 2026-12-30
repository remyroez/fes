#include <mojo8/mojo8.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

/* Minimal NES-spec smoke test verifying MOJO-8 package resolution, linking, and state round-trip. */
int main(void) {
    const mojo8_config_t config = {
        .video = {
            .width = 256U,
            .height = 240U,
            .tile_width = 8U,
            .tile_height = 8U,
            .attribute_cell_width = 16U,
            .attribute_cell_height = 16U,
            .palette_size = 64U,
            .bg_palette_count = 4U,
            .obj_palette_count = 4U,
            .colors_per_palette = 4U,
            .pattern_table_count = 2U,
            .tiles_per_pattern_table = 256U,
            .nametable_count = 2U,
            .max_sprites = 64U,
            .max_sprites_per_scanline = 8U,
        },
        .audio = {
            .sample_rate = 44100U,
            .clock_hz = 1789773U,
            .output_channels = 2U,
            .pulse_channels = 2U,
            .triangle_channels = 1U,
            .noise_channels = 1U,
            .dmc_channels = 1U,
            .dmc_memory_bytes = 4096U,
            .mixer = MOJO8_AUDIO_MIXER_NES_NONLINEAR,
            .frame_seq_mode = MOJO8_AUDIO_FRAME_SEQ_4_STEP,
            .enable_filter = true,
        },
    };

    if (mojo8_config_validate(&config) != MOJO8_OK) {
        fprintf(stderr, "mojo8_config_validate failed\n");
        return 1;
    }

    mojo8_context_t* ctx = NULL;
    if (mojo8_create(&config, &ctx) != MOJO8_OK) {
        fprintf(stderr, "mojo8_create failed\n");
        return 1;
    }

    const uint8_t backdrop = 33U;
    if (mojo8_video_set_backdrop_color(ctx, backdrop) != MOJO8_OK) {
        fprintf(stderr, "mojo8_video_set_backdrop_color failed\n");
        mojo8_destroy(ctx);
        return 1;
    }

    const mojo8_pulse_params_t pulse = {
        .enabled = true,
        .timer_period = mojo8_audio_mhz_to_pulse_period(config.audio.clock_hz, 440000U),
        .duty = MOJO8_DUTY_50,
        .envelope = {
            .constant_volume = true,
            .volume_or_period = 12U,
        },
    };
    if (mojo8_audio_set_pulse(ctx, 0U, &pulse) != MOJO8_OK) {
        fprintf(stderr, "mojo8_audio_set_pulse failed\n");
        mojo8_destroy(ctx);
        return 1;
    }

    static uint8_t frame[256U * 240U];
    static int16_t pcm[(44100U / 60U) * 2U];

    if (mojo8_step_frame(ctx) != MOJO8_OK) {
        fprintf(stderr, "mojo8_step_frame failed\n");
        mojo8_destroy(ctx);
        return 1;
    }
    if (mojo8_video_render(ctx, frame, 256U) != MOJO8_OK) {
        fprintf(stderr, "mojo8_video_render failed\n");
        mojo8_destroy(ctx);
        return 1;
    }
    if (frame[0] != backdrop) {
        fprintf(stderr, "unexpected backdrop pixel: got %u, want %u\n", frame[0], backdrop);
        mojo8_destroy(ctx);
        return 1;
    }
    if (mojo8_audio_render(ctx, pcm, 44100U / 60U) != MOJO8_OK) {
        fprintf(stderr, "mojo8_audio_render failed\n");
        mojo8_destroy(ctx);
        return 1;
    }

    const size_t state_size = mojo8_state_size(ctx);
    if (state_size == 0U) {
        fprintf(stderr, "mojo8_state_size returned 0\n");
        mojo8_destroy(ctx);
        return 1;
    }

    uint8_t* state_buf = (uint8_t*)malloc(state_size);
    if (state_buf == NULL) {
        fprintf(stderr, "malloc failed\n");
        mojo8_destroy(ctx);
        return 1;
    }

    size_t written = 0U;
    if (mojo8_state_save(ctx, state_buf, state_size, &written) != MOJO8_OK ||
        written != state_size) {
        fprintf(stderr, "mojo8_state_save failed\n");
        free(state_buf);
        mojo8_destroy(ctx);
        return 1;
    }
    if (mojo8_state_load(ctx, state_buf, written) != MOJO8_OK) {
        fprintf(stderr, "mojo8_state_load failed\n");
        free(state_buf);
        mojo8_destroy(ctx);
        return 1;
    }

    free(state_buf);
    printf("FES smoke test passed (MOJO-8 %s, state=%zu bytes)\n", mojo8_version_string(), state_size);
    mojo8_destroy(ctx);
    return 0;
}
