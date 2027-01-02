#include "internal.h"

#include <stdlib.h>

/*
 * Save state layout, little-endian:
 *
 *   0    u8[8]  magic "FESST01\0"
 *   8    u32    format version
 *   12   u32    header size (96)
 *   16   u64    total size
 *   24   u8[32] SHA-256 of the cartridge's WebAssembly binary
 *   56   u32    CRC-32 of the whole state with this field set to 0
 *   60   u32    reserved, 0
 *   64   u64    size of the core section   (this file, video.c, audio.c)
 *   72   u64    size of the MOJO-8 section (mojo8_state_save(), verbatim)
 *   80   u64    size of the VM section     (vm_wamr.c)
 *   88   u64    reserved, 0
 *   96   the three sections
 *
 * Version 2 dropped the copies of the PPU registers, VRAM, and DMC level from the core section, which
 * the MOJO-8 section has anyway. Version 1 is not accepted.
 */
#define FES_STATE_VERSION 2U
#define FES_STATE_HEADER_BYTES 96U
#define FES_STATE_CRC_OFFSET 56U

static const uint8_t fes_state_magic[8] = {'F', 'E', 'S', 'S', 'T', '0', '1', 0U};

/* ---- Saving ---- */

static void fes_write_core(const fes_console_t* console, fes_writer_t* w) {
    fes_put_u64(w, console->frame_count);
    fes_put_u64(w, console->prng);
    fes_put_bytes(w, console->held, sizeof(console->held));
    fes_put_bytes(w, console->pressed, sizeof(console->pressed));
    fes_put_bytes(w, console->released, sizeof(console->released));
    fes_video_write_state(&console->video, w);
    fes_audio_write_state(&console->audio, w);
}

bool fes_state_total(const fes_state_sizes_t* sizes, uint64_t max, uint64_t* out) {
    uint64_t total = 0U;
    const bool fits = fes_size_add(&total, FES_STATE_HEADER_BYTES, max) &&
                      fes_size_add(&total, sizes->core, max) &&
                      fes_size_add(&total, sizes->mojo, max) &&
                      fes_size_add(&total, sizes->vm, max);
    *out = fits ? total : 0U;
    return fits;
}

/* Returns false if the state cannot be represented or is larger than `max_total`. */
static bool fes_measure(
    const fes_console_t* console,
    size_t max_total,
    uint32_t max_aux,
    fes_state_sizes_t* sizes,
    size_t* out_total
) {
    fes_writer_t core = {NULL, 0U};
    fes_writer_t vm = {NULL, 0U};
    fes_write_core(console, &core);
    if (!fes_vm_write_state(console->vm, &vm, max_aux)) {
        return false;
    }
    sizes->core = core.pos;
    sizes->mojo = mojo8_state_size(console->mojo);
    sizes->vm = vm.pos;
    uint64_t total;
    if (!fes_state_total(sizes, max_total, &total)) {
        return false;
    }
    *out_total = (size_t)total;
    return true;
}

size_t fes_state_size_within(const fes_console_t* console, size_t max_total, uint32_t max_aux) {
    fes_state_sizes_t sizes;
    size_t total;
    if (console == NULL || console->vm == NULL ||
        !fes_measure(console, max_total, max_aux, &sizes, &total)) {
        return 0U;
    }
    return total;
}

size_t fes_state_size(const fes_console_t* console) {
    return fes_state_size_within(console, SIZE_MAX, UINT32_MAX);
}

static uint32_t fes_state_crc(const uint8_t* state, size_t size) {
    static const uint8_t zeros[4] = {0U};
    uint32_t crc = fes_crc32(0U, state, FES_STATE_CRC_OFFSET);
    crc = fes_crc32(crc, zeros, sizeof(zeros));
    const size_t rest = FES_STATE_CRC_OFFSET + sizeof(zeros);
    return fes_crc32(crc, state + rest, size - rest);
}

fes_status_t fes_state_save_within(
    fes_console_t* console,
    void* out,
    size_t size,
    size_t* out_written,
    size_t max_total,
    uint32_t max_aux
) {
    if (console == NULL || out == NULL) {
        return FES_ERR_INVALID_ARG;
    }
    fes_status_t status = fes_console_enter(console);
    if (status != FES_OK) {
        return status;
    }
    if (console->vm == NULL) {
        return fes_console_fail(console, FES_ERR_NO_CARTRIDGE, "no cartridge loaded");
    }
    if (console->faulted) {
        return FES_ERR_TRAP;
    }
    fes_state_sizes_t sizes;
    size_t total;
    if (!fes_measure(console, max_total, max_aux, &sizes, &total)) {
        return fes_console_fail(console, FES_ERR_LIMIT, "state is too large for this platform");
    }
    if (size < total) {
        return fes_console_fail(console, FES_ERR_BUFFER_TOO_SMALL, "state buffer is too small");
    }

    uint8_t* bytes = (uint8_t*)out;
    fes_writer_t w = {bytes, 0U};
    fes_put_bytes(&w, fes_state_magic, sizeof(fes_state_magic));
    fes_put_u32(&w, FES_STATE_VERSION);
    fes_put_u32(&w, FES_STATE_HEADER_BYTES);
    fes_put_u64(&w, total);
    fes_put_bytes(&w, console->cart.sha256, sizeof(console->cart.sha256));
    fes_put_u32(&w, 0U); /* CRC, filled in below. */
    fes_put_u32(&w, 0U);
    fes_put_u64(&w, sizes.core);
    fes_put_u64(&w, sizes.mojo);
    fes_put_u64(&w, sizes.vm);
    fes_put_u64(&w, 0U);

    fes_write_core(console, &w);
    uint8_t* mojo = fes_put_span(&w, sizes.mojo);
    status = fes_status_from_mojo8(
        mojo8_state_save(console->mojo, mojo, (size_t)sizes.mojo, NULL)
    );
    if (status != FES_OK) {
        return fes_console_fail(console, status, "MOJO-8 could not save its state");
    }
    (void)fes_vm_write_state(console->vm, &w, max_aux); /* Already measured. */

    fes_writer_t crc = {bytes, FES_STATE_CRC_OFFSET};
    fes_put_u32(&crc, fes_state_crc(bytes, total));
    if (out_written != NULL) {
        *out_written = total;
    }
    return FES_OK;
}

fes_status_t fes_state_save(fes_console_t* console, void* out, size_t size, size_t* out_written) {
    return fes_state_save_within(console, out, size, out_written, SIZE_MAX, UINT32_MAX);
}

/* ---- Loading ---- */

/* A decoded core section. Large because of the sound banks, so it lives on the heap. */
typedef struct fes_core_snapshot {
    uint64_t frame_count;
    uint64_t prng;
    uint8_t held[FES_PLAYER_COUNT];
    uint8_t pressed[FES_PLAYER_COUNT];
    uint8_t released[FES_PLAYER_COUNT];
    fes_video_snapshot_t video;
    fes_audio_t audio;
} fes_core_snapshot_t;

static void fes_read_core(fes_reader_t* r, bool dev_mode, fes_core_snapshot_t* out) {
    out->frame_count = fes_get_u64(r);
    out->prng = fes_get_u64(r);
    fes_get_bytes(r, out->held, sizeof(out->held));
    fes_get_bytes(r, out->pressed, sizeof(out->pressed));
    fes_get_bytes(r, out->released, sizeof(out->released));
    fes_video_read_state(r, dev_mode, &out->video);
    fes_audio_read_state(r, &out->audio);
    fes_require(r, r->pos == r->size);
}

/* Checks the header and splits the state into its sections. */
static fes_status_t fes_read_header(
    fes_console_t* console,
    const uint8_t* data,
    size_t size,
    fes_reader_t* core,
    fes_reader_t* mojo,
    fes_reader_t* vm
) {
    fes_reader_t r = {data, size, 0U, true};
    const uint8_t* magic = fes_get_span(&r, sizeof(fes_state_magic));
    if (magic == NULL || memcmp(magic, fes_state_magic, sizeof(fes_state_magic)) != 0) {
        return fes_console_fail(console, FES_ERR_BAD_FORMAT, "not a FES save state");
    }
    const uint32_t version = fes_get_u32(&r);
    const uint32_t header_size = fes_get_u32(&r);
    const uint64_t total = fes_get_u64(&r);
    const uint8_t* sha256 = fes_get_span(&r, FES_SHA256_BYTES);
    const uint32_t crc = fes_get_u32(&r);
    const uint32_t reserved0 = fes_get_u32(&r);
    const uint64_t core_size = fes_get_u64(&r);
    const uint64_t mojo_size = fes_get_u64(&r);
    const uint64_t vm_size = fes_get_u64(&r);
    const uint64_t reserved1 = fes_get_u64(&r);
    if (!r.ok) {
        return fes_console_fail(console, FES_ERR_BAD_FORMAT, "state is truncated");
    }
    if (version != FES_STATE_VERSION) {
        return fes_console_fail(console, FES_ERR_UNSUPPORTED, "unknown state format version");
    }
    if (header_size != FES_STATE_HEADER_BYTES || total < FES_STATE_HEADER_BYTES || total > size) {
        return fes_console_fail(console, FES_ERR_BAD_FORMAT, "state is truncated");
    }
    if (fes_state_crc(data, (size_t)total) != crc || reserved0 != 0U || reserved1 != 0U) {
        return fes_console_fail(console, FES_ERR_BAD_FORMAT, "state is corrupted");
    }
    if (memcmp(sha256, console->cart.sha256, FES_SHA256_BYTES) != 0) {
        return fes_console_fail(console, FES_ERR_MISMATCH, "state belongs to another cartridge");
    }
    /* Subtracting avoids overflow: every size is compared with what is left. */
    const uint64_t body = total - FES_STATE_HEADER_BYTES;
    if (core_size > body || mojo_size > body - core_size ||
        vm_size != body - core_size - mojo_size) {
        return fes_console_fail(console, FES_ERR_BAD_FORMAT, "state has invalid section sizes");
    }
    const fes_reader_t core_reader = {data + FES_STATE_HEADER_BYTES, (size_t)core_size, 0U, true};
    const fes_reader_t mojo_reader = {core_reader.in + core_size, (size_t)mojo_size, 0U, true};
    const fes_reader_t vm_reader = {mojo_reader.in + mojo_size, (size_t)vm_size, 0U, true};
    *core = core_reader;
    *mojo = mojo_reader;
    *vm = vm_reader;
    return FES_OK;
}

fes_status_t fes_state_load(fes_console_t* console, const void* data, size_t size) {
    if (console == NULL || data == NULL) {
        return FES_ERR_INVALID_ARG;
    }
    fes_status_t status = fes_console_enter(console);
    if (status != FES_OK) {
        return status;
    }
    if (console->vm == NULL) {
        return fes_console_fail(console, FES_ERR_NO_CARTRIDGE, "no cartridge loaded");
    }

    /* Phase 1: decode, validate, and allocate. Nothing visible changes. */
    fes_reader_t core_reader;
    fes_reader_t mojo_reader;
    fes_reader_t vm_reader;
    status = fes_read_header(
        console, (const uint8_t*)data, size, &core_reader, &mojo_reader, &vm_reader
    );
    if (status != FES_OK) {
        return status;
    }
    fes_core_snapshot_t* core = (fes_core_snapshot_t*)calloc(1U, sizeof(*core));
    if (core == NULL) {
        return fes_console_fail(console, FES_ERR_OUT_OF_MEMORY, "cannot decode the state");
    }
    fes_vm_snapshot_t vm;
    memset(&vm, 0, sizeof(vm));
    fes_read_core(&core_reader, console->dev_mode, core);
    if (!core_reader.ok) {
        status = FES_ERR_BAD_FORMAT;
    }
    if (status == FES_OK) {
        status = fes_vm_prepare_state(console->vm, &vm_reader, &vm);
    }
    if (status == FES_OK && vm_reader.pos != vm_reader.size) {
        status = FES_ERR_BAD_FORMAT;
    }
    if (status == FES_OK && !fes_video_prepare_state(&console->video, &core->video)) {
        status = FES_ERR_OUT_OF_MEMORY;
    }

    /* Phase 2: MOJO-8 goes first because it can still refuse, atomically. The rest cannot fail. */
    if (status == FES_OK) {
        status = fes_status_from_mojo8(
            mojo8_state_load(console->mojo, mojo_reader.in, mojo_reader.size)
        );
    }
    if (status != FES_OK) {
        fes_vm_discard_state(&vm);
        fes_video_discard_state(&core->video);
        free(core);
        return fes_console_fail(console, status, "state contains invalid data");
    }
    fes_vm_apply_state(console->vm, &vm);
    console->frame_count = core->frame_count;
    console->prng = core->prng;
    memcpy(console->held, core->held, sizeof(console->held));
    memcpy(console->pressed, core->pressed, sizeof(console->pressed));
    memcpy(console->released, core->released, sizeof(console->released));
    fes_video_apply_state(console, &core->video);
    core->audio.mojo = console->mojo;
    console->audio = core->audio;
    /* Like the CHR banks: the copy that FES keeps wins if the two sections disagree. */
    (void)mojo8_audio_dmc_write_memory(
        console->mojo, 0U, console->audio.dmc_memory, sizeof(console->audio.dmc_memory)
    );
    console->faulted = false;
    console->error.text[0] = '\0';
    console->pcm_history_pos = 0U;
    console->pcm_history_count = 0U;
    free(core);
    return FES_OK;
}
