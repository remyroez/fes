#ifndef FES_HOST_CARTS_H
#define FES_HOST_CARTS_H

/* Cartridges for host tests. The caller frees them with bytes_free(). */

/* First, so that test_util.h does not include them inside extern "C". */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <fes/fes.h>

#ifdef __cplusplus
extern "C" {
#endif

#include "test_util.h"

#define COUNTER_ADDRESS 0x100U
#define BOOT_SAVE_ADDRESS 0x200U

/*
 * ID "org.fes.counter", titled "Counter\nTest". fes_init() reads the first 4 bytes of the save data
 * to BOOT_SAVE_ADDRESS. Every frame increments the u32 at COUNTER_ADDRESS and writes it to the start
 * of the save data, asking for a commit if `commit`.
 */
bytes_t counter_cart(bool commit);

/* Without metadata. Writes one byte at `offset` of the save data in every frame. */
bytes_t big_save_cart(int32_t offset);

typedef enum prompt_time { PROMPT_ON_BOOT, PROMPT_ON_RESET, PROMPT_ON_UPDATE } prompt_time_t;

/* Asks for more save memory than it gets silently, at the given time. */
bytes_t prompting_cart(prompt_time_t time);

/* Increments the first u32 of the save data in fes_init(), and commits. fes_update() does nothing. */
bytes_t boot_commit_cart(void);

/* Counts frames at COUNTER_ADDRESS and shows palette entry number `count` everywhere. */
bytes_t backdrop_cart(void);

/* Crashes in fes_init(), or in the third fes_update(). */
bytes_t crashing_cart(bool while_booting);

/* Fills both nametables, scrolls to (x, y), and shows no sprites. */
bytes_t background_cart(int32_t mirroring, int32_t x, int32_t y);

#ifdef __cplusplus
}
#endif

#endif /* FES_HOST_CARTS_H */
