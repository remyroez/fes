#include "internal.h"

#include <stdlib.h>

bool fes_save_init(fes_save_t* save) {
    memset(save, 0, sizeof(*save));
    save->data = (uint8_t*)calloc(1U, FES_SAVE_AUTO_BYTES);
    save->capacity = save->data == NULL ? 0U : FES_SAVE_AUTO_BYTES;
    return save->data != NULL;
}

void fes_save_free(fes_save_t* save) {
    free(save->data);
    memset(save, 0, sizeof(*save));
}

void fes_save_clear(fes_save_t* save) {
    memset(save->data, 0, save->capacity);
    save->size = 0U;
    save->confirmed = 0U;
    save->denied = false;
    save->dirty = false;
    save->commit_requested = false;
}

/* Applies the size policy of docs/spec.md section 6.2 to a request for more save data. */
static fes_status_t fes_save_authorize(fes_console_t* console, uint64_t size) {
    fes_save_t* save = &console->save;
    if (console->dev_mode || size <= FES_SAVE_AUTO_BYTES || size <= save->confirmed) {
        return FES_OK;
    }
    const fes_host_callbacks_t* host = &console->config.callbacks;
    if (size > FES_SAVE_CONFIRM_BYTES || host->on_save_resize_request == NULL) {
        return FES_ERR_LIMIT;
    }
    /* Asking only once keeps a cartridge from flooding the user with dialogs. */
    save->denied =
        save->denied || !host->on_save_resize_request((size_t)size, save->size, host->user_data);
    if (save->denied) {
        return FES_ERR_DENIED;
    }
    save->confirmed = (size_t)size;
    return FES_OK;
}

/* Sets the size to at least `size`, without asking. New bytes are 0. */
static fes_status_t fes_save_resize(fes_save_t* save, uint64_t size) {
    if (size > FES_SAVE_MAX_BYTES_DEV) {
        return FES_ERR_LIMIT;
    }
    if (size > save->capacity) {
        uint8_t* data = (uint8_t*)realloc(save->data, (size_t)size);
        if (data == NULL) {
            return FES_ERR_OUT_OF_MEMORY;
        }
        memset(data + save->capacity, 0, (size_t)size - save->capacity);
        save->data = data;
        save->capacity = (size_t)size;
    }
    if (size > save->size) {
        save->size = (size_t)size;
    }
    return FES_OK;
}

fes_status_t fes_save_grow(fes_console_t* console, uint64_t size) {
    if (size <= console->save.size) {
        return FES_OK;
    }
    const fes_status_t status = fes_save_authorize(console, size);
    return status == FES_OK ? fes_save_resize(&console->save, size) : status;
}

fes_status_t fes_save_write(
    fes_console_t* console,
    int32_t offset,
    const uint8_t* data,
    size_t size
) {
    if (offset < 0) {
        return FES_ERR_OUT_OF_RANGE;
    }
    if (size == 0U) {
        return FES_OK;
    }
    const fes_status_t status = fes_save_grow(console, (uint64_t)offset + size);
    if (status == FES_OK) {
        memcpy(console->save.data + offset, data, size);
        console->save.dirty = true;
    }
    return status;
}

/* ---- Loading a cartridge ---- */

fes_status_t fes_save_prepare(
    const fes_save_t* save,
    bool dev_mode,
    const void* data,
    size_t size,
    uint32_t save_bytes,
    fes_save_stage_t* out,
    fes_error_t* error
) {
    memset(out, 0, sizeof(*out));
    if (size > (dev_mode ? FES_SAVE_MAX_BYTES_DEV : FES_SAVE_CONFIRM_BYTES)) {
        return fes_error_set(
            error, FES_ERR_LIMIT, "save data is larger than %s", dev_mode ? "2 GiB - 1" : "1 MiB"
        );
    }
    out->size = size > 0U ? size : save_bytes;
    out->has_data = size > 0U;
    if (size > 0U) {
        /* A copy, because this may be the console's own save data, which is about to be cleared. */
        out->block = (uint8_t*)malloc(size);
    } else if (save_bytes > save->capacity &&
               save_bytes <= (dev_mode ? FES_SAVE_MAX_BYTES_DEV : FES_SAVE_CONFIRM_BYTES)) {
        out->block = (uint8_t*)calloc(1U, save_bytes);
    } else {
        return FES_OK; /* It fits already, or the policy is going to refuse it. */
    }
    if (out->block == NULL) {
        return fes_error_set(error, FES_ERR_OUT_OF_MEMORY, "cannot allocate the save data");
    }
    if (size > 0U) {
        memcpy(out->block, data, size);
    }
    return FES_OK;
}

void fes_save_discard(fes_save_stage_t* stage) {
    free(stage->block);
    stage->block = NULL;
}

void fes_save_start(fes_console_t* console, fes_save_stage_t* stage) {
    fes_save_t* save = &console->save;
    if (stage->has_data) {
        save->confirmed = stage->size; /* The host is trusted. */
    } else if (fes_save_authorize(console, stage->size) != FES_OK) {
        fes_save_discard(stage);
        return;
    }
    if (stage->size > save->capacity && stage->block != NULL) {
        free(save->data);
        save->data = stage->block;
        save->capacity = stage->size;
        stage->block = NULL;
    } else if (stage->has_data) {
        memcpy(save->data, stage->block, stage->size);
    }
    save->size = stage->size <= save->capacity ? stage->size : 0U;
    fes_save_discard(stage);
}

/* ---- Host API ---- */

uint8_t* fes_save_data(fes_console_t* console, size_t* out_size) {
    if (out_size != NULL) {
        *out_size = console == NULL ? 0U : console->save.size;
    }
    return console == NULL ? NULL : console->save.data;
}

fes_status_t fes_save_import(fes_console_t* console, const void* data, size_t size) {
    if (console == NULL || (data == NULL && size > 0U)) {
        return FES_ERR_INVALID_ARG;
    }
    fes_status_t status = fes_console_enter(console);
    if (status != FES_OK) {
        return status;
    }
    if (size > FES_SAVE_CONFIRM_BYTES && !console->dev_mode) {
        return fes_console_fail(console, FES_ERR_LIMIT, "save data is larger than 1 MiB");
    }
    fes_save_t* save = &console->save;
    const size_t old_size = save->size;
    save->size = 0U;
    status = fes_save_resize(save, size);
    if (status != FES_OK) {
        save->size = old_size;
        return fes_console_fail(console, status, "cannot allocate save data");
    }
    if (size > 0U) {
        memmove(save->data, data, size);
    }
    /* Bytes past the end must read as 0 if the save data grows again. */
    memset(save->data + size, 0, save->capacity - size);
    save->confirmed = size > save->confirmed ? size : save->confirmed;
    save->dirty = false;
    return FES_OK;
}

bool fes_save_is_dirty(const fes_console_t* console) {
    return console != NULL && console->save.dirty;
}

void fes_save_clear_dirty(fes_console_t* console) {
    if (console != NULL) {
        console->save.dirty = false;
    }
}

bool fes_save_take_commit_request(fes_console_t* console) {
    if (console == NULL || !console->save.commit_requested) {
        return false;
    }
    console->save.commit_requested = false;
    return true;
}
