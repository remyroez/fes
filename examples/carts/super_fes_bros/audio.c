#include "game.h"

/* FSFX/FBGM v1, assets.h. The cart target (wasm32) is little endian.
 * Fixed-width streams let us resolve every bank-relative offset at compile time. */
#define END 0x80
#define R 0x81
#define STEP(n) 0x82, (n)
#define VOL(n) 0x83, FES_ENV_VOLUME(n)
#define DUTY(n) 0x84, (n)

typedef struct {
    uint8_t magic[4], version, flags;
    uint16_t count;
    uint32_t index[EFFECTS];
    struct {
        uint32_t mask, offset;
        uint8_t notes[20];
    } fx[EFFECTS];
} Effects;

#define FX(i) offsetof(Effects, fx[i])
#define SOUND(i, ch, ...) [i] = {1u << (ch), offsetof(Effects, fx[i].notes), {__VA_ARGS__, END}}
static const Effects effects = {
    {'F', 'S', 'F', 'X'},
    1,
    0,
    EFFECTS,
    {FX(JUMP), FX(CHIME), FX(BREAK), FX(RISE), FX(GROW), FX(STOMP), FX(HURT), FX(MISS), FX(LIFE),
     FX(VICTORY)},
    {SOUND(JUMP, 0, DUTY(1), VOL(8), STEP(2), 55, 60, 64, 67, 69, 70, 71),
     SOUND(CHIME, 0, VOL(9), STEP(3), 85, 92, VOL(4), 92),
     SOUND(BREAK, 3, VOL(10), STEP(2), 5, 11, 9, VOL(5), 12, 14),
     SOUND(RISE, 0, VOL(8), STEP(3), 64, 69, 67, 72, 70, 75),
     SOUND(GROW, 0, VOL(9), STEP(4), 69, 76, 73, 80, 77, 84, 88),
     SOUND(STOMP, 0, VOL(10), STEP(2), 72, 61, 55, 49),
     SOUND(HURT, 0, VOL(10), STEP(3), 70, 64, 66, 60, 62, 56),
     SOUND(MISS, 0, VOL(9), STEP(6), 66, 58, R, 59, 54, 49, 43),
     SOUND(LIFE, 0, VOL(9), STEP(4), 76, 81, 88, 85, 90, 93),
     SOUND(VICTORY, 3, VOL(7), STEP(3), 4, 7, R, 4, R, 5, 3, VOL(3), 6, 8)}};

typedef struct {
    uint8_t magic[4], version, flags;
    uint16_t count;
    uint32_t index[4];
    struct {
        uint32_t mask, melody, bass, drums;
        uint8_t pulse[48], triangle[32], noise[24];
    } song[4];
} Music;
#define TRACK(i) offsetof(Music, song[i])
#define PARTS(i)                                                                                   \
    13, offsetof(Music, song[i].pulse), offsetof(Music, song[i].triangle),                         \
        offsetof(Music, song[i].noise)

/* Original loops. Each rhythm part spans the same number of ticks as its lead. */
static const Music music = {
    {'F', 'B', 'G', 'M'},
    1,
    0,
    4,
    {TRACK(0), TRACK(1), TRACK(2), TRACK(3)},
    {{PARTS(MEADOW),
      {VOL(5), DUTY(1), STEP(8), 73, R,  76, 78, R,  76, 71, 69, 73, 71, R,  66, R,  69, 71,
       R,      73,      R,       76, 81, R,  80, 76, 73, 71, R,  68, 71, 76, 73, 71, R,  END},
      {STEP(16), 45, 52, 49, 52, 42, 49, 45, 49, 38, 45, 50, 45, 40, 47, 52, 44, END},
      {VOL(2), STEP(16), 10, 2, 5, 2, 10, R, 5, 2, 10, 2, 5, 2, 10, 2, 5, 4, END}},
     {PARTS(CAVERN),
      {VOL(4), DUTY(2), STEP(11), 62, R,  R, 69, R, 65, R,  R, 60, R, 64, R, 67, R, R,
       64,     58,      R,        R,  65, R, 69, R, 65, 64, R, 61, R, 57, R, R,  R, END},
      {STEP(22), 38, 45, 50, R, 36, 43, 48, R, 34, 41, 46, R, 33, 40, 45, 49, END},
      {VOL(2), STEP(22), R, 3, R, 10, R, 3, R, 10, R, 3, R, 10, 8, R, 4, R, END}},
     {PARTS(KEEP),
      {VOL(5), DUTY(0), STEP(7), 65, 68, R,  72, 71, R,  68, 65, 64, 67, 71, R,  76, R, 74,
       71,     65,      68,      R,  72, 77, R,  75, 72, 71, 68, 64, R,  63, 64, 68, R, END},
      {STEP(14), 41, 48, 41, 48, 40, 47, 40, 47, 37, 44, 37, 44, 40, 47, 44, 35, END},
      {VOL(3), STEP(14), 12, 3, 6, 3, 12, 3, 6, 5, 12, 3, 6, 3, 12, 6, 4, 4, END}},
     {PARTS(FANFARE),
      {VOL(7), STEP(6), 69, 73, 78, 76, R, 81, 85, 83, STEP(24), 88, END},
      {STEP(12), 38, 45, 40, 47, STEP(24), 45, END},
      {VOL(3), STEP(6), 10, R, 6, R, 10, 3, 6, 2, END}}}};

void load_sound(void) {
    OK(fes_sfx_load_bank(&effects, sizeof effects));
    OK(fes_bgm_load(&music, sizeof music));
}

void effect(int id) { OK(fes_sfx_play(id, 10 + id)); }
