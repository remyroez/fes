#include "internal.h"

/* ---- CHR tiles ---- */

void fes_chr_unpack_tile(const uint8_t tile[FES_TILE_BYTES], uint8_t pixels[FES_TILE_PIXELS]) {
    for (size_t i = 0U; i < FES_TILE_PIXELS; ++i) {
        const size_t row = i / 8U;
        const size_t shift = 7U - i % 8U;
        const uint32_t low = ((uint32_t)tile[row] >> shift) & 1U;
        const uint32_t high = ((uint32_t)tile[row + 8U] >> shift) & 1U;
        pixels[i] = (uint8_t)(low | (high << 1U));
    }
}

void fes_chr_pack_tile(const uint8_t pixels[FES_TILE_PIXELS], uint8_t tile[FES_TILE_BYTES]) {
    memset(tile, 0, FES_TILE_BYTES);
    for (size_t i = 0U; i < FES_TILE_PIXELS; ++i) {
        const size_t row = i / 8U;
        const size_t shift = 7U - i % 8U;
        tile[row] = (uint8_t)(tile[row] | ((pixels[i] & 1U) << shift));
        tile[row + 8U] = (uint8_t)(tile[row + 8U] | (((pixels[i] >> 1U) & 1U) << shift));
    }
}

/* ---- Timer periods ---- */

const uint16_t fes_noise_periods[16] = {
    4U, 8U, 16U, 32U, 64U, 96U, 128U, 160U, 202U, 254U, 380U, 508U, 762U, 1016U, 2034U, 4068U,
};

const uint16_t fes_dmc_periods[16] = {
    428U, 380U, 340U, 320U, 286U, 254U, 226U, 214U, 190U, 160U, 142U, 128U, 106U, 84U, 72U, 54U,
};

/* Equal temperament in millihertz. A table keeps floating point out of the deterministic core. */
static const uint32_t fes_note_mhz[128] = {
    8176U, 8662U, 9177U, 9723U, 10301U, 10913U, 11562U, 12250U,
    12978U, 13750U, 14568U, 15434U, 16352U, 17324U, 18354U, 19445U,
    20602U, 21827U, 23125U, 24500U, 25957U, 27500U, 29135U, 30868U,
    32703U, 34648U, 36708U, 38891U, 41203U, 43654U, 46249U, 48999U,
    51913U, 55000U, 58270U, 61735U, 65406U, 69296U, 73416U, 77782U,
    82407U, 87307U, 92499U, 97999U, 103826U, 110000U, 116541U, 123471U,
    130813U, 138591U, 146832U, 155563U, 164814U, 174614U, 184997U, 195998U,
    207652U, 220000U, 233082U, 246942U, 261626U, 277183U, 293665U, 311127U,
    329628U, 349228U, 369994U, 391995U, 415305U, 440000U, 466164U, 493883U,
    523251U, 554365U, 587330U, 622254U, 659255U, 698456U, 739989U, 783991U,
    830609U, 880000U, 932328U, 987767U, 1046502U, 1108731U, 1174659U, 1244508U,
    1318510U, 1396913U, 1479978U, 1567982U, 1661219U, 1760000U, 1864655U, 1975533U,
    2093005U, 2217461U, 2349318U, 2489016U, 2637020U, 2793826U, 2959955U, 3135963U,
    3322438U, 3520000U, 3729310U, 3951066U, 4186009U, 4434922U, 4698636U, 4978032U,
    5274041U, 5587652U, 5919911U, 6271927U, 6644875U, 7040000U, 7458620U, 7902133U,
    8372018U, 8869844U, 9397273U, 9956063U, 10548082U, 11175303U, 11839822U, 12543854U,
};

uint16_t fes_pulse_note_period(uint32_t midi_note) {
    const uint32_t note = midi_note < 128U ? midi_note : 127U;
    return mojo8_audio_mhz_to_pulse_period(FES_AUDIO_CLOCK_HZ, fes_note_mhz[note]);
}

uint16_t fes_triangle_note_period(uint32_t midi_note) {
    const uint32_t note = midi_note < 128U ? midi_note : 127U;
    return mojo8_audio_mhz_to_triangle_period(FES_AUDIO_CLOCK_HZ, fes_note_mhz[note]);
}

/* ---- Sound banks ---- */

static uint32_t fes_load_u32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8U) | ((uint32_t)p[2] << 16U) |
           ((uint32_t)p[3] << 24U);
}

/* Number of argument bytes of a command, or -1 if it does not exist. */
static int fes_sound_op_args(uint8_t op) {
    switch (op) {
    case FES_SOUND_OP_LENGTH:
    case FES_SOUND_OP_VOLUME:
    case FES_SOUND_OP_DUTY:
    case FES_SOUND_OP_SWEEP:
    case FES_SOUND_OP_HOLD:
        return 1;
    case FES_SOUND_OP_PERIOD:
    case FES_SOUND_OP_SAMPLE:
        return 2;
    default:
        return op <= FES_SOUND_OP_SAMPLE ? 0 : -1;
    }
}

/* Checks the arguments of a complete command. `args` is only read if the command has any. */
static bool fes_sound_command_is_valid(uint8_t op, const uint8_t* args, uint32_t channel) {
    switch (op) {
    case FES_SOUND_OP_LENGTH:
    case FES_SOUND_OP_HOLD:
        return args[0] > 0U;
    case FES_SOUND_OP_VOLUME:
        return args[0] <= 0x3FU;
    case FES_SOUND_OP_DUTY:
        return args[0] <= 3U;
    case FES_SOUND_OP_PERIOD: {
        const uint32_t period = (uint32_t)args[0] | ((uint32_t)args[1] << 8U);
        if (channel == FES_APU_NOISE) {
            return period > 0U;
        }
        return channel != FES_APU_DMC && period <= MOJO8_AUDIO_MAX_TIMER_11BIT;
    }
    case FES_SOUND_OP_SAMPLE:
        return (uint32_t)args[0] * 64U + (uint32_t)args[1] * 16U + 1U <= FES_DMC_MEMORY_BYTES;
    default:
        if (op >= 0x80U) {
            return true;
        }
        return (channel != FES_APU_NOISE || op <= 0x1FU) &&
               (channel != FES_APU_DMC || op <= 0x0FU);
    }
}

/*
 * `checked` has a bit for every byte of the bank where a command starts from which a valid stream
 * for this kind of channel is already known to follow. This stream's commands are added to it.
 */
static bool fes_sound_stream_is_valid(
    const uint8_t* bank,
    size_t size,
    uint32_t offset,
    uint32_t channel,
    uint8_t checked[FES_SOUND_BANK_MAX_BYTES / 8U]
) {
    size_t pos = offset;
    while (pos < size) {
        const uint8_t bit = (uint8_t)(1U << (pos % 8U));
        if ((checked[pos / 8U] & bit) != 0U) {
            return true;
        }
        /* Premature, but one bad stream makes the whole bank invalid. */
        checked[pos / 8U] = (uint8_t)(checked[pos / 8U] | bit);
        const uint8_t op = bank[pos++];
        const int args = fes_sound_op_args(op);
        if (args < 0 || (size_t)args > size - pos ||
            !fes_sound_command_is_valid(op, bank + pos, channel)) {
            return false;
        }
        if (op == FES_SOUND_OP_END) {
            return true;
        }
        pos += (size_t)args;
    }
    return false;
}

bool fes_sound_find_stream(
    const uint8_t* bank,
    uint32_t id,
    uint32_t channel,
    uint32_t* out_offset
) {
    const uint32_t entry = fes_load_u32(&bank[8U + 4U * (size_t)id]);
    const uint32_t mask = bank[entry];
    if ((mask & (1U << channel)) == 0U) {
        return false;
    }
    size_t field = (size_t)entry + 4U;
    for (uint32_t ch = 0U; ch < channel; ++ch) {
        field += (mask & (1U << ch)) != 0U ? 4U : 0U;
    }
    *out_offset = fes_load_u32(&bank[field]);
    return true;
}

bool fes_sound_has_command_at(
    const uint8_t* bank,
    uint32_t start,
    uint32_t pos,
    const uint32_t* loop_pos
) {
    bool found_pos = false;
    bool found_loop = loop_pos == NULL;
    for (size_t at = start;;) {
        const uint8_t op = bank[at];
        found_pos = found_pos || at == pos;
        if (op == FES_SOUND_OP_END) {
            return found_pos && found_loop;
        }
        at += 1U + (size_t)fes_sound_op_args(op);
        found_loop = found_loop || (op == FES_SOUND_OP_LOOP && at == *loop_pos);
    }
}

fes_status_t fes_sound_bank_validate(
    fes_sound_kind_t kind,
    const void* data,
    size_t size,
    uint32_t* out_count
) {
    if (data == NULL || (kind != FES_SOUND_SFX && kind != FES_SOUND_BGM)) {
        return FES_ERR_INVALID_ARG;
    }
    if (size > FES_SOUND_BANK_MAX_BYTES) {
        return FES_ERR_LIMIT;
    }
    const uint8_t* bank = (const uint8_t*)data;
    if (size < 8U || memcmp(bank, kind == FES_SOUND_SFX ? "FSFX" : "FBGM", 4U) != 0) {
        return FES_ERR_BAD_FORMAT;
    }
    if (bank[4] != FES_SOUND_VERSION || bank[5] != 0U) {
        return FES_ERR_UNSUPPORTED;
    }
    const uint32_t count = (uint32_t)bank[6] | ((uint32_t)bank[7] << 8U);
    if (count == 0U || count > FES_SOUND_MAX_ENTRIES || size < 8U + 4U * (size_t)count) {
        return FES_ERR_BAD_FORMAT;
    }
    for (uint32_t i = 0U; i < count; ++i) {
        const uint32_t entry = fes_load_u32(&bank[8U + 4U * (size_t)i]);
        if (entry > size || size - entry < 4U) {
            return FES_ERR_BAD_FORMAT;
        }
        const uint8_t mask = bank[entry];
        if (mask == 0U || mask >= (1U << FES_APU_CHANNEL_COUNT) || bank[entry + 1U] != 0U ||
            bank[entry + 2U] != 0U || bank[entry + 3U] != 0U) {
            return FES_ERR_BAD_FORMAT;
        }
        size_t fields_size = 0U;
        for (uint32_t ch = 0U; ch < FES_APU_CHANNEL_COUNT; ++ch) {
            fields_size += (mask & (1U << ch)) != 0U ? 4U : 0U;
        }
        if (size - entry - 4U < fields_size) {
            return FES_ERR_BAD_FORMAT;
        }
    }

    /*
     * Entries may share streams, or the ends of streams. Remembering what has been checked keeps the
     * work proportional to the size of the bank. The rules differ between tone channels, noise, and
     * DMC, so each of these kinds takes a pass of its own.
     */
    static const uint8_t kinds[][2] = {
        {FES_APU_PULSE1, FES_APU_TRIANGLE},
        {FES_APU_NOISE, FES_APU_NOISE},
        {FES_APU_DMC, FES_APU_DMC},
    };
    for (size_t kind_index = 0U; kind_index < sizeof(kinds) / sizeof(kinds[0]); ++kind_index) {
        uint8_t checked[FES_SOUND_BANK_MAX_BYTES / 8U];
        memset(checked, 0, sizeof(checked));
        for (uint32_t i = 0U; i < count; ++i) {
            for (uint32_t ch = kinds[kind_index][0]; ch <= kinds[kind_index][1]; ++ch) {
                uint32_t offset;
                if (fes_sound_find_stream(bank, i, ch, &offset) &&
                    !fes_sound_stream_is_valid(bank, size, offset, ch, checked)) {
                    return FES_ERR_BAD_FORMAT;
                }
            }
        }
    }
    if (out_count != NULL) {
        *out_count = count;
    }
    return FES_OK;
}
