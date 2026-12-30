#ifndef _WIN32
#define _XOPEN_SOURCE 700 /* realpath(), fsync(), fchmod() */
#endif

#include "output.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#ifdef _WIN32
#include <io.h>
#include <process.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

#ifdef _WIN32

/*
 * The hosts pass UTF-8. The CLI passes its arguments, which are in the system's code page; such a
 * text is only by accident valid UTF-8. The result is owned.
 */
static wchar_t* widen(const char* path) {
    UINT code_page = CP_UTF8;
    int size = MultiByteToWideChar(code_page, MB_ERR_INVALID_CHARS, path, -1, NULL, 0);
    if (!size) {
        code_page = CP_ACP;
        size = MultiByteToWideChar(code_page, 0, path, -1, NULL, 0);
    }
    wchar_t* wide = size > 0 ? malloc((size_t)size * sizeof(*wide)) : NULL;
    if (!wide || !MultiByteToWideChar(code_page, 0, path, -1, wide, size)) {
        free(wide);
        errno = EINVAL;
        return NULL;
    }
    return wide;
}

/* Opens a file or directory only to ask about it, whatever others do with it. Follows links. */
static HANDLE open_for_query(const char* path) {
    wchar_t* wide = widen(path);
    if (!wide) {
        return INVALID_HANDLE_VALUE;
    }
    HANDLE handle = CreateFileW(wide, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    free(wide);
    return handle;
}

/* The path of an existing file behind all links, as UTF-8. */
static char* real_path(const char* path) {
    HANDLE handle = open_for_query(path);
    if (handle == INVALID_HANDLE_VALUE) {
        return NULL;
    }
    char* result = NULL;
    const DWORD room = GetFinalPathNameByHandleW(handle, NULL, 0, FILE_NAME_NORMALIZED);
    wchar_t* wide = room ? malloc((size_t)room * sizeof(*wide)) : NULL;
    if (wide) {
        const DWORD length = GetFinalPathNameByHandleW(handle, wide, room, FILE_NAME_NORMALIZED);
        const int size =
            length && length < room ? WideCharToMultiByte(CP_UTF8, 0, wide, -1, NULL, 0, NULL, NULL)
                                    : 0;
        result = size > 0 ? malloc((size_t)size) : NULL;
        if (result && !WideCharToMultiByte(CP_UTF8, 0, wide, -1, result, size, NULL, NULL)) {
            free(result);
            result = NULL;
        }
    }
    free(wide);
    CloseHandle(handle);
    return result;
}

static bool file_information(const char* path, BY_HANDLE_FILE_INFORMATION* out) {
    HANDLE handle = open_for_query(path);
    if (handle == INVALID_HANDLE_VALUE) {
        return false;
    }
    const bool ok = GetFileInformationByHandle(handle, out) != 0;
    CloseHandle(handle);
    return ok;
}

/* Also recognizes links, short names, and other spellings of a path. */
static bool is_same_file(const char* a, const char* b) {
    BY_HANDLE_FILE_INFORMATION info_a;
    BY_HANDLE_FILE_INFORMATION info_b;
    return file_information(a, &info_a) && file_information(b, &info_b) &&
           info_a.dwVolumeSerialNumber == info_b.dwVolumeSerialNumber &&
           info_a.nFileIndexHigh == info_b.nFileIndexHigh &&
           info_a.nFileIndexLow == info_b.nFileIndexLow;
}

static bool is_directly_writable(const char* path) {
    wchar_t* wide = widen(path);
    struct _stat64 info;
    const bool result = wide && !_wstat64(wide, &info) && !(info.st_mode & _S_IFREG);
    free(wide);
    return result;
}

static FILE* open_file(const char* path, const char* mode) {
    wchar_t* wide = widen(path);
    wchar_t* wide_mode = widen(mode);
    FILE* file = wide && wide_mode ? _wfopen(wide, wide_mode) : NULL;
    const int error = errno;
    free(wide);
    free(wide_mode);
    errno = error;
    return file;
}

static void remove_file(const char* path) {
    wchar_t* wide = widen(path);
    if (wide) {
        (void)_wremove(wide);
    }
    free(wide);
}

static bool prepare(FILE* file, const char* target) {
    (void)file;
    wchar_t* wide = widen(target);
    const bool ok = wide && (_waccess(wide, 0) || !_waccess(wide, 2));
    const int error = errno;
    free(wide);
    errno = error;
    return ok;
}

static bool flush_to_disk(FILE* file) {
    return !fflush(file) && !_commit(_fileno(file));
}

static bool replace(const char* from, const char* to) {
    wchar_t* wide_from = widen(from);
    wchar_t* wide_to = widen(to);
    const bool ok = wide_from && wide_to &&
                    MoveFileExW(wide_from, wide_to,
                                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    free(wide_from);
    free(wide_to);
    if (!ok) {
        errno = EACCES;
    }
    return ok;
}

static long process_id(void) {
    return (long)_getpid();
}

static bool is_separator(char c) {
    return c == '/' || c == '\\' || c == ':';
}

#else

static char* real_path(const char* path) {
    return realpath(path, NULL);
}

/* Also recognizes links, "./", and names on file systems that ignore case. */
static bool is_same_file(const char* a, const char* b) {
    struct stat info_a;
    struct stat info_b;
    return !stat(a, &info_a) && !stat(b, &info_b) && info_a.st_dev == info_b.st_dev &&
           info_a.st_ino == info_b.st_ino;
}

static bool is_directly_writable(const char* path) {
    struct stat info;
    return !stat(path, &info) && !S_ISREG(info.st_mode);
}

static FILE* open_file(const char* path, const char* mode) {
    return fopen(path, mode);
}

static void remove_file(const char* path) {
    (void)remove(path);
}

/* Treats an existing target as if the file were opened: write protection counts, and modes stay. */
static bool prepare(FILE* file, const char* target) {
    struct stat info;
    if (stat(target, &info)) {
        return errno == ENOENT;
    }
    return !access(target, W_OK) && !fchmod(fileno(file), info.st_mode & 0777);
}

static bool flush_to_disk(FILE* file) {
    if (fflush(file)) {
        return false;
    }
    /* Some file systems do not support this. */
    return !fsync(fileno(file)) || errno == EINVAL || errno == ENOTSUP;
}

static bool replace(const char* from, const char* to) {
    return !rename(from, to);
}

static long process_id(void) {
    return (long)getpid();
}

static bool is_separator(char c) {
    return c == '/';
}

#endif

static char* copy_text(const char* text) {
    const size_t size = strlen(text) + 1U;
    char* copy = malloc(size);
    if (copy) {
        memcpy(copy, text, size);
    }
    return copy;
}

/* Creates a new file next to `target`, and never opens one that exists. */
static FILE* create_temporary(const char* target, char** name) {
    size_t directory = strlen(target);
    while (directory && !is_separator(target[directory - 1U])) {
        --directory;
    }
    const size_t size = directory + 64U;
    *name = malloc(size);
    if (!*name) {
        return NULL;
    }
    memcpy(*name, target, directory);
    for (int i = 0; i < 100; ++i) {
        (void)snprintf(*name + directory, size - directory, ".fes-pack-%ld-%d.tmp", process_id(), i);
        FILE* file = open_file(*name, "wbx");
        if (file || errno != EEXIST) {
            return file;
        }
    }
    return NULL;
}

static bool failed(output_t* out) {
    (void)snprintf(
        out->error, sizeof(out->error), "cannot write %s: %s", out->name, strerror(errno)
    );
    return false;
}

bool output_open(output_t* out, const char* path, const char* const* inputs, size_t input_count) {
    *out = (output_t){.file = stdout, .name = "the standard output"};
    if (!path) {
        return true;
    }
    out->name = path;
    for (size_t i = 0; i < input_count; ++i) {
        if (inputs[i] && is_same_file(path, inputs[i])) {
            (void)snprintf(out->error, sizeof(out->error),
                           "the output %s is the same file as the input %s", path, inputs[i]);
            return false;
        }
    }
    if (is_directly_writable(path)) {
        out->file = open_file(path, "wb"); /* Fails for directories. */
        return out->file ? true : failed(out);
    }
    /* Behind a link, replace the file and not the link. */
    out->target = real_path(path);
    if (!out->target) {
        out->target = copy_text(path);
    }
    out->file = out->target ? create_temporary(out->target, &out->temporary) : NULL;
    if (out->file && prepare(out->file, out->target)) {
        return true;
    }
    (void)failed(out);
    if (out->file) {
        (void)fclose(out->file);
        remove_file(out->temporary);
    }
    free(out->temporary);
    free(out->target);
    return false;
}

bool output_close(output_t* out, bool ok) {
    bool written = !ferror(out->file);
    if (out->temporary && ok) {
        written = written && flush_to_disk(out->file);
    }
    const bool closed = (out->file == stdout ? fflush(stdout) : fclose(out->file)) == 0;
    written = written && closed;
    if (out->temporary) {
        written = written && (!ok || replace(out->temporary, out->target));
        if (!ok || !written) {
            const int error = errno;
            remove_file(out->temporary);
            errno = error;
        }
    }
    if (ok && !written) {
        (void)failed(out);
    }
    free(out->temporary);
    free(out->target);
    return ok && written;
}
