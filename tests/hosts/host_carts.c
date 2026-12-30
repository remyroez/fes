#include "host_carts.h"

static bytes_t finish(wb_t* b) {
    const bytes_t cart = wb_build(b);
    wb_free(b);
    return cart;
}

bytes_t counter_cart(bool commit) {
    static const char meta[] =
        "{\"schema\":1,\"id\":\"org.fes.counter\",\"title\":\"Counter\\nTest\",\"save_bytes\":4}";
    wb_t b;
    wb_init(&b);
    wb_custom(&b, "fes.meta", meta, sizeof(meta) - 1U);
    (void)wb_func(&b, "fes_init", "()");
    (void)API(&b, "fes_save_read", 0, (int32_t)BOOT_SAVE_ADDRESS, 4);
    wb_end(&b);
    (void)wb_func(&b, "fes_update", "()");
    wb_increment(&b, COUNTER_ADDRESS);
    (void)API(&b, "fes_save_write", 0, (int32_t)COUNTER_ADDRESS, 4);
    if (commit) {
        (void)API0(&b, "fes_save_commit");
    }
    wb_end(&b);
    return finish(&b);
}

bytes_t big_save_cart(int32_t offset) {
    wb_t b;
    wb_init(&b);
    wb_data(&b, 0U, "\x5A", 1U);
    wb_empty(&b, "fes_init");
    (void)wb_func(&b, "fes_update", "()");
    (void)API(&b, "fes_save_write", offset, 0, 1);
    wb_end(&b);
    return finish(&b);
}

bytes_t prompting_cart(prompt_time_t time) {
    if (time == PROMPT_ON_UPDATE) {
        return big_save_cart(70000);
    }
    wb_t b;
    wb_init(&b);
    wb_data(&b, 0U, "\x5A", 1U);
    (void)wb_func(&b, "fes_init", "()");
    if (time == PROMPT_ON_RESET) {
        /* fes_update() has left a mark in the save data. */
        (void)API(&b, "fes_save_read", 0, (int32_t)BOOT_SAVE_ADDRESS, 1);
        wb_const(&b, (int32_t)BOOT_SAVE_ADDRESS);
        wb_load(&b);
        wb_op(&b, 0x04U); /* if */
        wb_op(&b, 0x40U); /* without a result */
    }
    (void)API(&b, "fes_save_write", 70000, 0, 1);
    if (time == PROMPT_ON_RESET) {
        wb_op(&b, WB_END);
    }
    wb_end(&b);
    (void)wb_func(&b, "fes_update", "()");
    (void)API(&b, "fes_save_write", 0, 0, 1);
    wb_end(&b);
    return finish(&b);
}

bytes_t boot_commit_cart(void) {
    wb_t b;
    wb_init(&b);
    (void)wb_func(&b, "fes_init", "()");
    (void)API(&b, "fes_save_read", 0, (int32_t)COUNTER_ADDRESS, 4);
    wb_increment(&b, COUNTER_ADDRESS);
    (void)API(&b, "fes_save_write", 0, (int32_t)COUNTER_ADDRESS, 4);
    (void)API0(&b, "fes_save_commit");
    wb_end(&b);
    wb_empty(&b, "fes_update");
    return finish(&b);
}

bytes_t backdrop_cart(void) {
    wb_t b;
    wb_init(&b);
    wb_empty(&b, "fes_init");
    (void)wb_func(&b, "fes_update", "()");
    wb_increment(&b, COUNTER_ADDRESS);
    wb_const(&b, (int32_t)COUNTER_ADDRESS);
    wb_load(&b);
    wb_call(&b, "fes_pal_set_backdrop");
    wb_op(&b, 0x1AU); /* drop */
    wb_end(&b);
    return finish(&b);
}

bytes_t crashing_cart(bool while_booting) {
    wb_t b;
    wb_init(&b);
    (void)wb_func(&b, "fes_init", "()");
    if (while_booting) {
        wb_op(&b, WB_UNREACHABLE);
    }
    wb_end(&b);
    (void)wb_func(&b, "fes_update", "()");
    wb_if_frame(&b, 2);
    wb_op(&b, WB_UNREACHABLE);
    wb_op(&b, WB_END);
    wb_end(&b);
    return finish(&b);
}

bytes_t background_cart(int32_t mirroring, int32_t x, int32_t y) {
    uint8_t tiles[8U * FES_TILE_BYTES];
    uint32_t seed = 1U;
    for (size_t i = 0U; i < sizeof(tiles); ++i) {
        tiles[i] = (uint8_t)test_random(&seed);
    }
    wb_t b;
    wb_init(&b);
    wb_data(&b, 0x1000U, tiles, sizeof(tiles));
    (void)wb_func(&b, "fes_init", "()");
    (void)API(&b, "fes_chr_load_bank_2bpp", 5, 0x1000, (int32_t)sizeof(tiles));
    (void)API(&b, "fes_chr_map_1k", 4, 5);
    (void)API(&b, "fes_chr_set_bg_table", 1);
    (void)API(&b, "fes_pal_set_backdrop", 0x21);
    for (int32_t p = 0; p < 4; ++p) {
        (void)API(&b, "fes_pal_set_bg", p, 0x01 + p, 0x12 + p, 0x26 + p);
    }
    (void)API(&b, "fes_bg_clear", 0, 1, 1);
    (void)API(&b, "fes_bg_clear", 1, 2, 2);
    for (int32_t i = 0; i < 24; ++i) {
        (void)API(&b, "fes_bg_set_tile", i % 2, (7 * i) % 32, (5 * i) % 30, i % 8);
        (void)API(&b, "fes_bg_set_attr", i % 2, (3 * i) % 16, (4 * i) % 15, i % 4);
    }
    (void)API(&b, "fes_bg_set_mirroring", mirroring);
    (void)API(&b, "fes_bg_set_scroll", x, y);
    wb_end(&b);
    wb_empty(&b, "fes_update");
    return finish(&b);
}
