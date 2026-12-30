#include "internal.h"

/* Packed argument bits of the low-level API. sdk/c/fes.h defines the same values. */
#define FES_ENV_VALUE_MASK 0x0FU
#define FES_ENV_CONSTANT 0x10U
#define FES_ENV_LOOP 0x20U
#define FES_ENV_RESTART 0x40U  /* trigger */
#define FES_SWEEP_RELOAD 0x100U /* trigger */
#define FES_LENGTH_VALUE_MASK 0xFFU
#define FES_LENGTH_ENABLE 0x100U
#define FES_LENGTH_RELOAD 0x200U /* trigger */
#define FES_LENGTH_PHASE 0x400U  /* trigger, pulse only */
#define FES_LENGTH_OFF 0x800U
#define FES_LINEAR_VALUE_MASK 0x7FU
#define FES_LINEAR_CONTROL 0x80U
#define FES_LINEAR_ENABLE 0x100U
#define FES_LINEAR_RELOAD 0x200U /* trigger */
#define FES_DMC_LOOP 0x01U
#define FES_DMC_IRQ 0x02U

/* One-shot actions of a register write; everything else is stored in fes_apu_regs_t. */
typedef struct fes_triggers {
    bool envelope;
    bool sweep;
    bool length;
    bool linear;
    bool phase;
} fes_triggers_t;

static fes_channel_t* fes_channel(fes_console_t* console, uint32_t ch) {
    return &console->audio.channels[ch];
}

/* ---- Register writes ---- */

static mojo8_audio_envelope_t fes_unpack_envelope(uint8_t vol_env, bool restart) {
    const mojo8_audio_envelope_t envelope = {
        .constant_volume = (vol_env & FES_ENV_CONSTANT) != 0U,
        .loop = (vol_env & FES_ENV_LOOP) != 0U,
        .volume_or_period = (uint8_t)(vol_env & FES_ENV_VALUE_MASK),
        .restart = restart,
    };
    return envelope;
}

static fes_status_t fes_write_pulse(
    fes_console_t* console,
    uint32_t ch,
    const fes_apu_regs_t* regs,
    fes_triggers_t triggers
) {
    const mojo8_pulse_params_t params = {
        .enabled = regs->enabled,
        .timer_period = regs->period,
        .duty = (mojo8_pulse_duty_t)regs->duty,
        .pan = MOJO8_PAN_CENTER,
        .envelope = fes_unpack_envelope(regs->vol_env, triggers.envelope),
        .sweep = {
            .enabled = (regs->sweep & 0x80U) != 0U,
            .period = (uint8_t)((regs->sweep >> 4U) & 7U),
            .negate = (regs->sweep & 0x08U) != 0U,
            .shift = (uint8_t)(regs->sweep & 7U),
            .ones_complement = ch == FES_APU_PULSE1,
            .reload = triggers.sweep,
        },
        .length_enabled = (regs->length & FES_LENGTH_ENABLE) != 0U,
        .length_counter = (uint8_t)(regs->length & FES_LENGTH_VALUE_MASK),
        .reload_length = triggers.length,
        .reset_phase = triggers.phase,
    };
    fes_channel(console, ch)->regs = *regs;
    return fes_status_from_mojo8(mojo8_audio_set_pulse(console->mojo, (uint8_t)ch, &params));
}

static fes_status_t fes_write_triangle(
    fes_console_t* console,
    const fes_apu_regs_t* regs,
    fes_triggers_t triggers
) {
    const mojo8_triangle_params_t params = {
        .enabled = regs->enabled,
        .timer_period = regs->period,
        .pan = MOJO8_PAN_CENTER,
        .linear_enabled = (regs->linear & FES_LINEAR_ENABLE) != 0U,
        .control_flag = (regs->linear & FES_LINEAR_CONTROL) != 0U,
        .linear_reload = (uint8_t)(regs->linear & FES_LINEAR_VALUE_MASK),
        .reload_linear = triggers.linear,
        .length_enabled = (regs->length & FES_LENGTH_ENABLE) != 0U,
        .length_counter = (uint8_t)(regs->length & FES_LENGTH_VALUE_MASK),
        .reload_length = triggers.length,
    };
    fes_channel(console, FES_APU_TRIANGLE)->regs = *regs;
    return fes_status_from_mojo8(mojo8_audio_set_triangle(console->mojo, 0U, &params));
}

static fes_status_t fes_write_noise(
    fes_console_t* console,
    const fes_apu_regs_t* regs,
    fes_triggers_t triggers
) {
    const mojo8_noise_params_t params = {
        .enabled = regs->enabled,
        .timer_period = regs->period,
        .mode = regs->duty != 0U ? MOJO8_NOISE_SHORT : MOJO8_NOISE_LONG,
        .pan = MOJO8_PAN_CENTER,
        .envelope = fes_unpack_envelope(regs->vol_env, triggers.envelope),
        .length_enabled = (regs->length & FES_LENGTH_ENABLE) != 0U,
        .length_counter = (uint8_t)(regs->length & FES_LENGTH_VALUE_MASK),
        .reload_length = triggers.length,
    };
    fes_channel(console, FES_APU_NOISE)->regs = *regs;
    return fes_status_from_mojo8(mojo8_audio_set_noise(console->mojo, 0U, &params));
}

/* Starts the sample described by `regs`, or stops the channel if it is not enabled. */
static fes_status_t fes_write_dmc(fes_console_t* console, const fes_apu_regs_t* regs) {
    fes_channel(console, FES_APU_DMC)->regs = *regs;
    if (!regs->enabled) {
        return fes_status_from_mojo8(mojo8_audio_dmc_stop(console->mojo, 0U));
    }
    const mojo8_dmc_play_t play = {
        .timer_period = regs->period,
        .sample_offset = regs->dmc_offset,
        .sample_length = regs->dmc_length,
        .loop = (regs->dmc_flags & FES_DMC_LOOP) != 0U,
        .irq_enabled = (regs->dmc_flags & FES_DMC_IRQ) != 0U,
        .pan = MOJO8_PAN_CENTER,
    };
    return fes_status_from_mojo8(mojo8_audio_dmc_start(console->mojo, 0U, &play));
}

static void fes_silence(fes_console_t* console, uint32_t ch) {
    const fes_triggers_t none = {false, false, false, false, false};
    fes_apu_regs_t regs;
    memset(&regs, 0, sizeof(regs));
    switch (ch) {
    case FES_APU_PULSE1:
    case FES_APU_PULSE2:
        (void)fes_write_pulse(console, ch, &regs, none);
        break;
    case FES_APU_TRIANGLE:
        (void)fes_write_triangle(console, &regs, none);
        break;
    case FES_APU_NOISE:
        regs.period = fes_noise_periods[0]; /* 0 is not a valid period. */
        (void)fes_write_noise(console, &regs, none);
        break;
    default:
        (void)fes_write_dmc(console, &regs);
        break;
    }
}

/* ---- Low-level API ---- */

/* The channel now belongs to the cartridge until it is released or a new sound claims it. */
static void fes_claim(fes_console_t* console, uint32_t ch) {
    fes_channel(console, ch)->direct = true;
    fes_channel(console, ch)->owner = FES_APU_OWNER_DIRECT;
}

static bool fes_has_only(int32_t value, uint32_t bits) {
    return ((uint32_t)value & ~bits) == 0U;
}

/* args: channel, period, duty, vol_env, sweep, len_flags */
fes_status_t fes_audio_direct_pulse(fes_console_t* console, const int32_t args[6]) {
    const uint32_t env = (uint32_t)args[3];
    const uint32_t sweep = (uint32_t)args[4];
    const uint32_t length = (uint32_t)args[5];
    if (!fes_has_only(args[3], 0x7FU) || !fes_has_only(args[4], 0x1FFU) ||
        !fes_has_only(args[5], 0xFFFU)) {
        return FES_ERR_INVALID_ARG;
    }
    if (args[0] < 0 || args[0] > 1 || !fes_has_only(args[1], MOJO8_AUDIO_MAX_TIMER_11BIT) ||
        !fes_has_only(args[2], 3U)) {
        return FES_ERR_OUT_OF_RANGE;
    }
    const uint32_t ch = (uint32_t)args[0];
    const fes_apu_regs_t regs = {
        .enabled = (length & FES_LENGTH_OFF) == 0U,
        .period = (uint16_t)args[1],
        .duty = (uint8_t)args[2],
        .vol_env = (uint8_t)(env & ~FES_ENV_RESTART),
        .sweep = (uint8_t)(sweep & 0xFFU),
        .length = (uint16_t)(length & (FES_LENGTH_VALUE_MASK | FES_LENGTH_ENABLE)),
    };
    const fes_triggers_t triggers = {
        .envelope = (env & FES_ENV_RESTART) != 0U,
        .sweep = (sweep & FES_SWEEP_RELOAD) != 0U,
        .length = (length & FES_LENGTH_RELOAD) != 0U,
        .phase = (length & FES_LENGTH_PHASE) != 0U,
    };
    fes_claim(console, ch);
    return fes_write_pulse(console, ch, &regs, triggers);
}

/* args: period, linear, len_flags */
fes_status_t fes_audio_direct_triangle(fes_console_t* console, const int32_t args[3]) {
    const uint32_t linear = (uint32_t)args[1];
    const uint32_t length = (uint32_t)args[2];
    if (!fes_has_only(args[1], 0x3FFU) || !fes_has_only(args[2], 0xBFFU)) {
        return FES_ERR_INVALID_ARG;
    }
    if (!fes_has_only(args[0], MOJO8_AUDIO_MAX_TIMER_11BIT)) {
        return FES_ERR_OUT_OF_RANGE;
    }
    const fes_apu_regs_t regs = {
        .enabled = (length & FES_LENGTH_OFF) == 0U,
        .period = (uint16_t)args[0],
        .linear = (uint16_t)(linear & ~FES_LINEAR_RELOAD),
        .length = (uint16_t)(length & (FES_LENGTH_VALUE_MASK | FES_LENGTH_ENABLE)),
    };
    const fes_triggers_t triggers = {
        .length = (length & FES_LENGTH_RELOAD) != 0U,
        .linear = (linear & FES_LINEAR_RELOAD) != 0U,
    };
    fes_claim(console, FES_APU_TRIANGLE);
    return fes_write_triangle(console, &regs, triggers);
}

/* args: period, short_mode, vol_env, len_flags */
fes_status_t fes_audio_direct_noise(fes_console_t* console, const int32_t args[4]) {
    const uint32_t env = (uint32_t)args[2];
    const uint32_t length = (uint32_t)args[3];
    if (!fes_has_only(args[1], 1U) || !fes_has_only(args[2], 0x7FU) ||
        !fes_has_only(args[3], 0xBFFU)) {
        return FES_ERR_INVALID_ARG;
    }
    if (args[0] < 1 || args[0] > UINT16_MAX) {
        return FES_ERR_OUT_OF_RANGE;
    }
    const fes_apu_regs_t regs = {
        .enabled = (length & FES_LENGTH_OFF) == 0U,
        .period = (uint16_t)args[0],
        .duty = (uint8_t)args[1],
        .vol_env = (uint8_t)(env & ~FES_ENV_RESTART),
        .length = (uint16_t)(length & (FES_LENGTH_VALUE_MASK | FES_LENGTH_ENABLE)),
    };
    const fes_triggers_t triggers = {
        .envelope = (env & FES_ENV_RESTART) != 0U,
        .length = (length & FES_LENGTH_RELOAD) != 0U,
    };
    fes_claim(console, FES_APU_NOISE);
    return fes_write_noise(console, &regs, triggers);
}

/* args: period, offset, len, flags */
fes_status_t fes_audio_direct_dmc(fes_console_t* console, const int32_t args[4]) {
    if (!fes_has_only(args[3], FES_DMC_LOOP | FES_DMC_IRQ)) {
        return FES_ERR_INVALID_ARG;
    }
    const int64_t end = (int64_t)args[1] + args[2];
    if (args[0] < 1 || args[0] > UINT16_MAX || args[1] < 0 || args[2] < 1 ||
        end > (int64_t)FES_DMC_MEMORY_BYTES) {
        return FES_ERR_OUT_OF_RANGE;
    }
    const fes_apu_regs_t regs = {
        .enabled = true,
        .period = (uint16_t)args[0],
        .dmc_offset = (uint16_t)args[1],
        .dmc_length = (uint16_t)args[2],
        .dmc_flags = (uint8_t)args[3],
    };
    fes_claim(console, FES_APU_DMC);
    return fes_write_dmc(console, &regs);
}

fes_status_t fes_audio_stop_dmc(fes_console_t* console) {
    fes_apu_regs_t regs = fes_channel(console, FES_APU_DMC)->regs;
    regs.enabled = false;
    fes_claim(console, FES_APU_DMC);
    return fes_write_dmc(console, &regs);
}

fes_status_t fes_audio_set_dmc_level(fes_console_t* console, int32_t level) {
    if (!fes_has_only(level, MOJO8_AUDIO_MAX_DMC_LEVEL)) {
        return FES_ERR_OUT_OF_RANGE;
    }
    console->audio.dmc_level = (uint8_t)level;
    return fes_status_from_mojo8(mojo8_audio_dmc_set_level(console->mojo, 0U, (uint8_t)level));
}

fes_status_t fes_audio_write_dmc(
    fes_console_t* console,
    int32_t offset,
    const uint8_t* data,
    size_t size
) {
    if (offset < 0 || (size_t)offset > FES_DMC_MEMORY_BYTES ||
        size > FES_DMC_MEMORY_BYTES - (size_t)offset) {
        return FES_ERR_OUT_OF_RANGE;
    }
    if (size == 0U) {
        return FES_OK;
    }
    memcpy(console->audio.dmc_memory + offset, data, size);
    return fes_status_from_mojo8(
        mojo8_audio_dmc_write_memory(console->mojo, (size_t)offset, data, size)
    );
}

fes_status_t fes_audio_release(fes_console_t* console, int32_t channel) {
    if (channel < -1 || channel >= (int32_t)FES_APU_CHANNEL_COUNT) {
        return FES_ERR_OUT_OF_RANGE;
    }
    for (int32_t ch = 0; ch < (int32_t)FES_APU_CHANNEL_COUNT; ++ch) {
        if (channel == -1 || channel == ch) {
            /* The next driver tick silences the channel or gives it back to a sound. */
            console->audio.channels[ch].direct = false;
        }
    }
    return FES_OK;
}

void fes_audio_on_dmc_finish(mojo8_context_t* ctx, uint8_t channel, void* user_data) {
    (void)ctx;
    (void)channel;
    fes_console_t* console = (fes_console_t*)user_data;
    fes_console_call_callback(console, FES_VM_ENTRY_ON_DMC_FINISH, NULL, 0U);
}

/* ---- Streams ---- */

/* Prepares `player` for an entry of a validated bank. Returns the entry's channel mask. */
static uint32_t fes_player_start(
    fes_player_t* player,
    const fes_sound_bank_t* bank,
    uint32_t id,
    uint32_t serial
) {
    memset(player, 0, sizeof(*player));
    player->active = true;
    player->id = (uint16_t)id;
    player->serial = serial;

    uint32_t mask = 0U;
    for (uint32_t ch = 0U; ch < FES_APU_CHANNEL_COUNT; ++ch) {
        fes_stream_t* s = &player->streams[ch];
        if (!fes_sound_find_stream(bank->data, id, ch, &s->start)) {
            continue;
        }
        mask |= 1U << ch;
        s->active = true;
        s->dirty = true;
        s->note_length = 1U;
        s->vol_env = FES_ENV_CONSTANT | FES_ENV_VALUE_MASK;
        s->duty = ch == FES_APU_NOISE ? 0U : 2U;
        s->period = ch == FES_APU_NOISE ? fes_noise_periods[0] : 0U;
        s->pos = s->start;
    }
    return mask;
}

static void fes_stream_note(fes_stream_t* s, uint32_t ch, uint8_t note) {
    switch (ch) {
    case FES_APU_PULSE1:
    case FES_APU_PULSE2:
        s->period = fes_pulse_note_period(note);
        break;
    case FES_APU_TRIANGLE:
        s->period = fes_triangle_note_period(note);
        break;
    case FES_APU_NOISE:
        s->period = fes_noise_periods[note & 0x0FU];
        s->duty = (note & 0x10U) != 0U ? 1U : 0U;
        break;
    default:
        s->period = fes_dmc_periods[note & 0x0FU];
        break;
    }
    s->sweep = s->next_sweep;
    s->sounding = true;
    s->retrigger = true;
    s->dirty = true;
    s->wait = s->note_length;
}

/*
 * Runs one stream for a frame. `loop_song` is NULL for a sound effect. The bank and, after loading a
 * state, the position were validated; bounds checks and masks are a second line of defense.
 *
 * A stream may run any number of commands before it waits. It cannot hang: positions only increase
 * until END, and reaching END a second time without a wait proves that the loop never waits.
 */
static void fes_stream_tick(
    fes_stream_t* s,
    uint32_t ch,
    const fes_sound_bank_t* bank,
    const bool* loop_song
) {
    /* A DMC trigger belongs to the note's frame. If another owner had the
     * channel then, the sample must not start late when ownership returns. */
    if (ch == FES_APU_DMC) {
        s->retrigger = false;
    }
    if (s->wait > 0U) {
        --s->wait;
    }
    bool looped = false;
    while (s->wait == 0U) {
        if (s->pos >= bank->size) {
            s->active = false;
            return;
        }
        const uint8_t op = bank->data[s->pos++];
        const uint8_t a = s->pos < bank->size ? bank->data[s->pos] : 0U;
        const uint8_t b = s->pos + 1U < bank->size ? bank->data[s->pos + 1U] : 0U;
        switch (op) {
        case FES_SOUND_OP_END:
            if (looped || (loop_song != NULL ? !*loop_song : !s->has_loop)) {
                s->active = false;
                return;
            }
            looped = true;
            s->pos = s->has_loop ? s->loop_pos : s->start;
            break;
        case FES_SOUND_OP_REST:
            s->sounding = false;
            s->retrigger = false;
            s->dirty = true;
            s->wait = s->note_length;
            break;
        case FES_SOUND_OP_LENGTH:
            s->note_length = a > 0U ? a : 1U;
            s->pos += 1U;
            break;
        case FES_SOUND_OP_VOLUME:
            s->vol_env = a & 0x3FU;
            s->dirty = true;
            s->pos += 1U;
            break;
        case FES_SOUND_OP_DUTY:
            s->duty = ch == FES_APU_NOISE ? (a & 1U) : (a & 3U);
            s->dirty = true;
            s->pos += 1U;
            break;
        case FES_SOUND_OP_SWEEP:
            s->next_sweep = a;
            s->pos += 1U;
            break;
        case FES_SOUND_OP_HOLD:
            s->wait = a > 0U ? a : 1U;
            s->pos += 1U;
            break;
        case FES_SOUND_OP_PERIOD: {
            const uint32_t period = (uint32_t)a | ((uint32_t)b << 8U);
            if (ch == FES_APU_NOISE) {
                s->period = period > 0U ? (uint16_t)period : 1U;
            } else {
                s->period = (uint16_t)(period & MOJO8_AUDIO_MAX_TIMER_11BIT);
            }
            s->sweep = s->next_sweep;
            s->sounding = ch != FES_APU_DMC;
            s->dirty = true;
            s->pos += 2U;
            break;
        }
        case FES_SOUND_OP_LOOP:
            s->has_loop = true;
            s->loop_pos = s->pos;
            break;
        case FES_SOUND_OP_SAMPLE:
            s->sample_offset = a & 63U;
            s->sample_length = b;
            s->pos += 2U;
            break;
        default:
            if (op >= 0x80U) {
                s->active = false;
                return;
            }
            fes_stream_note(s, ch, op);
            break;
        }
    }
}

static void fes_player_tick(
    fes_player_t* player,
    const fes_sound_bank_t* bank,
    const bool* loop_song
) {
    if (!player->active) {
        return;
    }
    bool any = false;
    for (uint32_t ch = 0U; ch < FES_APU_CHANNEL_COUNT; ++ch) {
        fes_stream_t* s = &player->streams[ch];
        if (s->active) {
            fes_stream_tick(s, ch, bank, loop_song);
        }
        any = any || s->active;
    }
    player->active = any;
}

/* Writes a stream's current sound to its channel. `taken_over`: another owner played before. */
static void fes_stream_apply(
    fes_console_t* console,
    uint32_t ch,
    fes_stream_t* s,
    bool taken_over
) {
    fes_apu_regs_t regs;
    memset(&regs, 0, sizeof(regs));
    regs.enabled = s->sounding;
    regs.period = s->period;
    const fes_triggers_t triggers = {
        .envelope = s->retrigger,
        .sweep = s->retrigger || taken_over,
        .phase = s->retrigger,
    };
    switch (ch) {
    case FES_APU_PULSE1:
    case FES_APU_PULSE2:
        regs.duty = s->duty;
        regs.vol_env = s->vol_env;
        regs.sweep = s->sweep;
        (void)fes_write_pulse(console, ch, &regs, triggers);
        break;
    case FES_APU_TRIANGLE:
        regs.enabled = regs.enabled && (s->vol_env & FES_ENV_VALUE_MASK) != 0U;
        (void)fes_write_triangle(console, &regs, triggers);
        break;
    case FES_APU_NOISE:
        regs.duty = s->duty;
        regs.vol_env = s->vol_env;
        (void)fes_write_noise(console, &regs, triggers);
        break;
    default:
        /* Samples start with their note. One that was cut off by another owner is not resumed. */
        if (s->retrigger || taken_over || !s->sounding) {
            regs.enabled = s->retrigger;
            regs.dmc_offset = (uint16_t)(s->sample_offset * 64U);
            regs.dmc_length = (uint16_t)(s->sample_length * 16U + 1U);
            if (regs.dmc_offset + regs.dmc_length > (int32_t)FES_DMC_MEMORY_BYTES) {
                regs.enabled = false;
            }
            (void)fes_write_dmc(console, &regs);
        }
        break;
    }
    s->retrigger = false;
    s->dirty = false;
}

/* ---- Driver ---- */

/* The sound effect that plays on `ch`: highest priority first, then the most recent one. */
static fes_player_t* fes_best_sfx(fes_audio_t* a, uint32_t ch) {
    fes_player_t* best = NULL;
    for (uint32_t i = 0U; i < FES_SFX_VOICE_COUNT; ++i) {
        fes_player_t* p = &a->sfx[i];
        if (!p->active || !p->streams[ch].active) {
            continue;
        }
        if (best == NULL || p->priority > best->priority ||
            (p->priority == best->priority && p->serial > best->serial)) {
            best = p;
        }
    }
    return best;
}

void fes_audio_tick(fes_console_t* console) {
    fes_audio_t* a = &console->audio;
    if (!a->bgm_paused) {
        fes_player_tick(&a->bgm, &a->banks[FES_SOUND_BGM], &a->bgm.loop);
    }
    for (uint32_t i = 0U; i < FES_SFX_VOICE_COUNT; ++i) {
        fes_player_tick(&a->sfx[i], &a->banks[FES_SOUND_SFX], NULL);
    }

    for (uint32_t ch = 0U; ch < FES_APU_CHANNEL_COUNT; ++ch) {
        fes_channel_t* channel = &a->channels[ch];
        if (channel->direct) {
            continue;
        }
        fes_player_t* player = fes_best_sfx(a, ch);
        uint8_t owner = FES_APU_OWNER_SFX;
        if (player == NULL && a->bgm.active && !a->bgm_paused && a->bgm.streams[ch].active) {
            player = &a->bgm;
            owner = FES_APU_OWNER_BGM;
        }
        if (player == NULL) {
            if (channel->owner != FES_APU_OWNER_NONE) {
                channel->owner = FES_APU_OWNER_NONE;
                fes_silence(console, ch);
            }
            continue;
        }
        const bool taken_over = channel->owner != owner || channel->owner_serial != player->serial;
        channel->owner = owner;
        channel->owner_serial = player->serial;
        if (taken_over || player->streams[ch].dirty) {
            fes_stream_apply(console, ch, &player->streams[ch], taken_over);
        }
    }
}

/* A new sound takes its channels back from the low-level API. */
static void fes_reclaim(fes_audio_t* a, uint32_t mask) {
    for (uint32_t ch = 0U; ch < FES_APU_CHANNEL_COUNT; ++ch) {
        if ((mask & (1U << ch)) != 0U) {
            a->channels[ch].direct = false;
        }
    }
}

fes_status_t fes_audio_load_bank(
    fes_console_t* console,
    fes_sound_kind_t kind,
    const uint8_t* data,
    size_t size
) {
    uint32_t count = 0U;
    const fes_status_t status = fes_sound_bank_validate(kind, data, size, &count);
    if (status != FES_OK) {
        return status;
    }
    /* The players point into the old bank, so stopping them is not enough. */
    fes_audio_t* a = &console->audio;
    if (kind == FES_SOUND_SFX) {
        memset(a->sfx, 0, sizeof(a->sfx));
    } else {
        memset(&a->bgm, 0, sizeof(a->bgm));
        a->bgm_paused = false;
    }
    fes_sound_bank_t* bank = &a->banks[kind];
    memcpy(bank->data, data, size);
    memset(bank->data + size, 0, sizeof(bank->data) - size);
    bank->size = (uint32_t)size;
    bank->count = count;
    return FES_OK;
}

fes_status_t fes_audio_play_sfx(fes_console_t* console, int32_t id, int32_t priority) {
    fes_audio_t* a = &console->audio;
    const fes_sound_bank_t* bank = &a->banks[FES_SOUND_SFX];
    if (id < 0 || (uint32_t)id >= bank->count || priority < 0 || priority > UINT8_MAX) {
        return FES_ERR_OUT_OF_RANGE;
    }
    /* Restart the effect if it is playing; else use a free voice; else replace the least one. */
    fes_player_t* target = NULL;
    for (uint32_t i = 0U; i < FES_SFX_VOICE_COUNT && target == NULL; ++i) {
        if (a->sfx[i].active && a->sfx[i].id == (uint32_t)id) {
            target = &a->sfx[i];
        }
    }
    for (uint32_t i = 0U; i < FES_SFX_VOICE_COUNT && target == NULL; ++i) {
        if (!a->sfx[i].active) {
            target = &a->sfx[i];
        }
    }
    if (target == NULL) {
        target = &a->sfx[0];
        for (uint32_t i = 1U; i < FES_SFX_VOICE_COUNT; ++i) {
            const fes_player_t* p = &a->sfx[i];
            if (p->priority < target->priority ||
                (p->priority == target->priority && p->serial < target->serial)) {
                target = &a->sfx[i];
            }
        }
        if (target->priority > priority) {
            return FES_ERR_LIMIT;
        }
    }
    const uint32_t mask = fes_player_start(target, bank, (uint32_t)id, ++a->next_serial);
    target->priority = (uint8_t)priority;
    fes_reclaim(a, mask);
    return FES_OK;
}

fes_status_t fes_audio_stop_sfx(fes_console_t* console, int32_t id) {
    if (id < -1) {
        return FES_ERR_OUT_OF_RANGE;
    }
    for (uint32_t i = 0U; i < FES_SFX_VOICE_COUNT; ++i) {
        fes_player_t* p = &console->audio.sfx[i];
        if (id == -1 || p->id == (uint32_t)id) {
            p->active = false;
        }
    }
    return FES_OK;
}

fes_status_t fes_audio_play_bgm(fes_console_t* console, int32_t id, bool loop) {
    fes_audio_t* a = &console->audio;
    const fes_sound_bank_t* bank = &a->banks[FES_SOUND_BGM];
    if (id < 0 || (uint32_t)id >= bank->count) {
        return FES_ERR_OUT_OF_RANGE;
    }
    const uint32_t mask = fes_player_start(&a->bgm, bank, (uint32_t)id, ++a->next_serial);
    a->bgm.loop = loop;
    a->bgm_paused = false;
    fes_reclaim(a, mask);
    return FES_OK;
}

void fes_audio_stop_bgm(fes_console_t* console) {
    console->audio.bgm.active = false;
    console->audio.bgm_paused = false;
}

void fes_audio_pause_bgm(fes_console_t* console, bool paused) {
    console->audio.bgm_paused = paused && console->audio.bgm.active;
}

/* ---- Life cycle and state ---- */

void fes_audio_reset(fes_console_t* console) {
    memset(&console->audio, 0, sizeof(console->audio));
}

static void fes_put_stream(fes_writer_t* w, const fes_stream_t* s) {
    fes_put_bool(w, s->active);
    fes_put_bool(w, s->sounding);
    fes_put_bool(w, s->retrigger);
    fes_put_bool(w, s->dirty);
    fes_put_bool(w, s->has_loop);
    fes_put_u8(w, s->note_length);
    fes_put_u8(w, s->vol_env);
    fes_put_u8(w, s->duty);
    fes_put_u8(w, s->sweep);
    fes_put_u8(w, s->next_sweep);
    fes_put_u8(w, s->sample_offset);
    fes_put_u8(w, s->sample_length);
    fes_put_u8(w, s->wait);
    fes_put_u16(w, s->period);
    fes_put_u32(w, s->start);
    fes_put_u32(w, s->pos);
    fes_put_u32(w, s->loop_pos);
}

static void fes_get_stream(fes_reader_t* r, fes_stream_t* s, uint32_t bank_size) {
    s->active = fes_get_bool(r);
    s->sounding = fes_get_bool(r);
    s->retrigger = fes_get_bool(r);
    s->dirty = fes_get_bool(r);
    s->has_loop = fes_get_bool(r);
    s->note_length = fes_get_u8(r);
    s->vol_env = fes_get_u8_max(r, 0x3FU);
    s->duty = fes_get_u8_max(r, 3U);
    s->sweep = fes_get_u8(r);
    s->next_sweep = fes_get_u8(r);
    s->sample_offset = fes_get_u8_max(r, 63U);
    s->sample_length = fes_get_u8(r);
    s->wait = fes_get_u8(r);
    s->period = fes_get_u16(r);
    s->start = fes_get_u32(r);
    s->pos = fes_get_u32(r);
    s->loop_pos = fes_get_u32(r);
    fes_require(r, s->start <= bank_size && s->pos <= bank_size && s->loop_pos <= bank_size);
}

/* Whether playing the stream could have led to these values. */
static bool fes_stream_is_valid(const fes_stream_t* s, uint32_t ch, const fes_sound_bank_t* bank) {
    if (s->note_length == 0U ||
        s->sample_offset * 64U + s->sample_length * 16U + 1U > FES_DMC_MEMORY_BYTES ||
        !fes_sound_has_command_at(
            bank->data, s->start, s->pos, s->has_loop ? &s->loop_pos : NULL
        )) {
        return false;
    }
    if (ch == FES_APU_NOISE) {
        return s->period > 0U && s->duty <= 1U;
    }
    if (ch != FES_APU_DMC) {
        return s->period <= MOJO8_AUDIO_MAX_TIMER_11BIT;
    }
    bool known_rate = s->period == 0U && !s->sounding; /* Before the first note. */
    for (size_t i = 0U; i < 16U; ++i) {
        known_rate = known_rate || s->period == fes_dmc_periods[i];
    }
    return known_rate;
}

/* What has ended is never looked at again, so only active players and streams are checked. */
static bool fes_player_is_valid(const fes_player_t* p, const fes_sound_bank_t* bank) {
    if (!p->active) {
        return p->id == 0U || p->id < bank->count;
    }
    if (p->id >= bank->count) {
        return false;
    }
    for (uint32_t ch = 0U; ch < FES_APU_CHANNEL_COUNT; ++ch) {
        const fes_stream_t* s = &p->streams[ch];
        uint32_t start;
        if (s->active && (!fes_sound_find_stream(bank->data, p->id, ch, &start) ||
                          s->start != start || !fes_stream_is_valid(s, ch, bank))) {
            return false;
        }
    }
    return true;
}

static void fes_put_player(fes_writer_t* w, const fes_player_t* p) {
    fes_put_bool(w, p->active);
    fes_put_bool(w, p->loop);
    fes_put_u8(w, p->priority);
    fes_put_u16(w, p->id);
    fes_put_u32(w, p->serial);
    for (size_t ch = 0U; ch < FES_APU_CHANNEL_COUNT; ++ch) {
        fes_put_stream(w, &p->streams[ch]);
    }
}

static void fes_get_player(fes_reader_t* r, fes_player_t* p, const fes_sound_bank_t* bank) {
    p->active = fes_get_bool(r);
    p->loop = fes_get_bool(r);
    p->priority = fes_get_u8(r);
    p->id = fes_get_u16(r);
    p->serial = fes_get_u32(r);
    for (uint32_t ch = 0U; ch < FES_APU_CHANNEL_COUNT; ++ch) {
        fes_get_stream(r, &p->streams[ch], bank->size);
    }
    fes_require(r, r->ok && fes_player_is_valid(p, bank));
}

static void fes_put_bank(fes_writer_t* w, const fes_sound_bank_t* bank) {
    fes_put_u32(w, bank->size);
    fes_put_bytes(w, bank->data, sizeof(bank->data));
}

static void fes_get_bank(fes_reader_t* r, fes_sound_bank_t* bank, fes_sound_kind_t kind) {
    bank->size = fes_get_u32(r);
    bank->count = 0U;
    fes_get_bytes(r, bank->data, sizeof(bank->data));
    if (r->ok && bank->size != 0U) {
        fes_require(
            r, fes_sound_bank_validate(kind, bank->data, bank->size, &bank->count) == FES_OK
        );
    }
}

/* The largest register values of each channel. Registers that a channel does not have stay 0. */
static const fes_apu_regs_t fes_regs_max[FES_APU_CHANNEL_COUNT] = {
    [FES_APU_PULSE1] = {
        .period = MOJO8_AUDIO_MAX_TIMER_11BIT, .duty = 3U, .vol_env = 0x3FU, .sweep = 0xFFU,
        .length = 0x1FFU,
    },
    [FES_APU_PULSE2] = {
        .period = MOJO8_AUDIO_MAX_TIMER_11BIT, .duty = 3U, .vol_env = 0x3FU, .sweep = 0xFFU,
        .length = 0x1FFU,
    },
    [FES_APU_TRIANGLE] = {
        .period = MOJO8_AUDIO_MAX_TIMER_11BIT, .linear = 0x1FFU, .length = 0x1FFU,
    },
    [FES_APU_NOISE] = {
        .period = UINT16_MAX, .duty = 1U, .vol_env = 0x3FU, .length = 0x1FFU,
    },
    [FES_APU_DMC] = {
        .period = UINT16_MAX, .dmc_offset = FES_DMC_MEMORY_BYTES - 1U,
        .dmc_length = FES_DMC_MEMORY_BYTES, .dmc_flags = FES_DMC_LOOP | FES_DMC_IRQ,
    },
};

static bool fes_channel_is_valid(const fes_channel_t* c, uint32_t ch) {
    const fes_apu_regs_t* r = &c->regs;
    const fes_apu_regs_t* max = &fes_regs_max[ch];
    const bool needs_period = r->enabled && (ch == FES_APU_NOISE || ch == FES_APU_DMC);
    return (!c->direct || c->owner == FES_APU_OWNER_DIRECT) && r->period <= max->period &&
           (r->period > 0U || !needs_period) && r->duty <= max->duty &&
           r->vol_env <= max->vol_env && r->sweep <= max->sweep && r->linear <= max->linear &&
           r->length <= max->length && r->dmc_offset <= max->dmc_offset &&
           r->dmc_length <= max->dmc_length && r->dmc_flags <= max->dmc_flags &&
           r->dmc_offset + r->dmc_length <= (int32_t)FES_DMC_MEMORY_BYTES;
}

void fes_audio_write_state(const fes_audio_t* audio, fes_writer_t* w) {
    fes_put_bank(w, &audio->banks[FES_SOUND_SFX]);
    fes_put_bank(w, &audio->banks[FES_SOUND_BGM]);
    for (size_t i = 0U; i < FES_APU_CHANNEL_COUNT; ++i) {
        const fes_channel_t* c = &audio->channels[i];
        fes_put_u8(w, c->owner);
        fes_put_u32(w, c->owner_serial);
        fes_put_bool(w, c->direct);
        fes_put_bool(w, c->regs.enabled);
        fes_put_u16(w, c->regs.period);
        fes_put_u8(w, c->regs.duty);
        fes_put_u8(w, c->regs.vol_env);
        fes_put_u8(w, c->regs.sweep);
        fes_put_u16(w, c->regs.linear);
        fes_put_u16(w, c->regs.length);
        fes_put_u16(w, c->regs.dmc_offset);
        fes_put_u16(w, c->regs.dmc_length);
        fes_put_u8(w, c->regs.dmc_flags);
    }
    for (size_t i = 0U; i < FES_SFX_VOICE_COUNT; ++i) {
        fes_put_player(w, &audio->sfx[i]);
    }
    fes_put_player(w, &audio->bgm);
    fes_put_bool(w, audio->bgm_paused);
    fes_put_u32(w, audio->next_serial);
    fes_put_u8(w, audio->dmc_level);
    fes_put_bytes(w, audio->dmc_memory, sizeof(audio->dmc_memory));
}

void fes_audio_read_state(fes_reader_t* r, fes_audio_t* out) {
    fes_get_bank(r, &out->banks[FES_SOUND_SFX], FES_SOUND_SFX);
    fes_get_bank(r, &out->banks[FES_SOUND_BGM], FES_SOUND_BGM);
    for (uint32_t i = 0U; i < FES_APU_CHANNEL_COUNT; ++i) {
        fes_channel_t* c = &out->channels[i];
        /* `regs` only feeds the debugger; MOJO-8 validates and restores the real registers. */
        c->owner = fes_get_u8_max(r, FES_APU_OWNER_BGM);
        c->owner_serial = fes_get_u32(r);
        c->direct = fes_get_bool(r);
        c->regs.enabled = fes_get_bool(r);
        c->regs.period = fes_get_u16(r);
        c->regs.duty = fes_get_u8(r);
        c->regs.vol_env = fes_get_u8(r);
        c->regs.sweep = fes_get_u8(r);
        c->regs.linear = fes_get_u16(r);
        c->regs.length = fes_get_u16(r);
        c->regs.dmc_offset = fes_get_u16(r);
        c->regs.dmc_length = fes_get_u16(r);
        c->regs.dmc_flags = fes_get_u8(r);
        fes_require(r, fes_channel_is_valid(c, i));
    }
    for (size_t i = 0U; i < FES_SFX_VOICE_COUNT; ++i) {
        fes_get_player(r, &out->sfx[i], &out->banks[FES_SOUND_SFX]);
    }
    fes_get_player(r, &out->bgm, &out->banks[FES_SOUND_BGM]);
    out->bgm_paused = fes_get_bool(r);
    fes_require(r, !out->bgm_paused || out->bgm.active);
    out->next_serial = fes_get_u32(r);
    out->dmc_level = fes_get_u8_max(r, MOJO8_AUDIO_MAX_DMC_LEVEL);
    fes_get_bytes(r, out->dmc_memory, sizeof(out->dmc_memory));
}
