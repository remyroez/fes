#ifndef FES_ASSETS_H
#define FES_ASSETS_H

#include "fes/types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Master palette ---- */

/* The 64 colors of the 2C02 as 0x00RRGGBB. */
extern const uint32_t fes_palette_rgb888[FES_PALETTE_SIZE];

/* ---- CHR tiles ---- */

/*
 * Convert between the NES 2bpp format (FES_TILE_BYTES per tile: 8 bytes with bit 0 of each pixel,
 * then 8 bytes with bit 1; the leftmost pixel is the most significant bit) and one byte per pixel.
 * Packing ignores all but the low two bits of each pixel.
 */
void fes_chr_unpack_tile(const uint8_t tile[FES_TILE_BYTES], uint8_t pixels[FES_TILE_PIXELS]);
void fes_chr_pack_tile(const uint8_t pixels[FES_TILE_PIXELS], uint8_t tile[FES_TILE_BYTES]);

/*
 * ---- FES Audio Format, version 1 ----
 *
 * The binary form of .fessfx and .fesbgm files, passed to fes_sfx_load_bank() and fes_bgm_load().
 * Both are "sound banks" that differ only in their magic. All integers are little-endian, and all
 * offsets count from the start of the bank.
 *
 *   Bank header
 *     0   u8[4]  magic            "FSFX" or "FBGM"
 *     4   u8     version          1
 *     5   u8     flags            0
 *     6   u16    count            1..FES_SOUND_MAX_ENTRIES sound effects or songs
 *     8   u32[count] entry offsets
 *
 *   Entry
 *     0   u8     channel mask     bit 0 pulse 1, 1 pulse 2, 2 triangle, 3 noise, 4 DMC; not 0
 *     1   u8[3]  reserved         0
 *     4   u32[]  stream offsets   one per set bit of the mask, lowest bit first
 *
 * A stream is a list of commands for one channel. The driver runs once per frame and executes
 * commands until one of them waits; there is no limit on how many that are. Streams may be shared
 * between entries.
 *
 *   0x00..0x7F       NOTE n       Start a note, then wait for the current length.
 *                                   pulse, triangle: MIDI note number
 *                                   noise: bits 0-3 index the NES period table (0 is the highest
 *                                          pitch), bit 4 selects the short mode; at most 0x1F
 *                                   DMC: bits 0-3 index the NES rate table (15 is the fastest);
 *                                        plays the current sample; at most 0x0F
 *   0x80             END          The stream ends, or loops: see below.
 *   0x81             REST         Silence the channel, then wait for the current length.
 *   0x82 n           LENGTH       Set the length to n frames (1..255). Initially 1.
 *   0x83 v           VOLUME       bits 0-3 volume or envelope period, bit 4 constant volume,
 *                                 bit 5 envelope loop, as in NES register $4000. Initially 0x1F.
 *                                 Affects a sounding note at once. The triangle has no volume: 0
 *                                 in bits 0-3 silences it.
 *   0x84 d           DUTY         Pulse duty 0..3. Initially 2 (50 %).
 *   0x85 s           SWEEP        Pulse sweep as in NES register $4001. Initially 0. Applies from
 *                                 the next NOTE or PERIOD.
 *   0x86 n           HOLD         Wait n frames (1..255) without changing anything.
 *   0x87 lo hi       PERIOD       Set the timer period directly and unsilence the channel, without
 *                                 restarting the envelope or waiting. Pulse and triangle: 0..2047;
 *                                 noise: 1..65535; not for DMC.
 *   0x88             LOOP         Marks where a loop continues.
 *   0x89 o l         SAMPLE       DMC sample at byte o * 64 of the sample RAM (o <= 63) with
 *                                 l * 16 + 1 bytes, like NES registers $4012 and $4013.
 *
 * At END, a song started with `loop` continues at its LOOP mark, or at the start of the stream
 * without one. A sound effect loops only if it has a LOOP mark, until it is stopped. Everything
 * else ends, which releases the channel. A stream also ends if it reaches END twice in one frame,
 * because its loop never waits.
 */

#define FES_SOUND_VERSION 1U
#define FES_SOUND_MAX_ENTRIES 256U
#define FES_SOUND_BANK_MAX_BYTES 65536U

typedef enum fes_sound_kind {
    FES_SOUND_SFX = 0,
    FES_SOUND_BGM = 1
} fes_sound_kind_t;

typedef enum fes_sound_op {
    FES_SOUND_OP_END = 0x80,
    FES_SOUND_OP_REST = 0x81,
    FES_SOUND_OP_LENGTH = 0x82,
    FES_SOUND_OP_VOLUME = 0x83,
    FES_SOUND_OP_DUTY = 0x84,
    FES_SOUND_OP_SWEEP = 0x85,
    FES_SOUND_OP_HOLD = 0x86,
    FES_SOUND_OP_PERIOD = 0x87,
    FES_SOUND_OP_LOOP = 0x88,
    FES_SOUND_OP_SAMPLE = 0x89
} fes_sound_op_t;

/*
 * Checks a whole bank, including every command of every stream. Returns FES_ERR_LIMIT if it is too
 * large, FES_ERR_UNSUPPORTED for another version, or FES_ERR_BAD_FORMAT. `out_count` may be NULL.
 */
fes_status_t fes_sound_bank_validate(
    fes_sound_kind_t kind,
    const void* data,
    size_t size,
    uint32_t* out_count
);

/* ---- NES timer periods ---- */

/* The NTSC noise periods and DMC rates of the 2A03, in APU cycles. */
extern const uint16_t fes_noise_periods[16];
extern const uint16_t fes_dmc_periods[16];

/* Timer period of a MIDI note (0..127; 69 is A4, 440 Hz). Notes out of reach are clamped. */
uint16_t fes_pulse_note_period(uint32_t midi_note);
uint16_t fes_triangle_note_period(uint32_t midi_note);

#ifdef __cplusplus
}
#endif

#endif /* FES_ASSETS_H */
