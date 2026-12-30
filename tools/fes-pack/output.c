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

static char* real_path(const char* path) {
    return _fullpath(NULL, path, 0);
}

static bool is_same_file(const char* a, const char* b) {
    char* full_a = real_path(a);
    char* full_b = real_path(b);
    const bool same = full_a && full_b && !_stricmp(full_a, full_b);
    free(full_a);
    free(full_b);
    return same;
}

static bool is_directly_writable(const char* path) {
    struct _stat64 info;
    return !_stat64(path, &info) && !(info.st_mode & _S_IFREG);
}

static bool prepare(FILE* file, const char* target) {
    (void)file;
    return _access(target, 0) || !_access(target, 2);
}

static bool flush_to_disk(FILE* file) {
    return !fflush(file) && !_commit(_fileno(file));
}

static bool replace(const char* from, const char* to) {
    if (MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        return true;
    }
    errno = EACCES;
    return false;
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
        FILE* file = fopen(*name, "wbx");
        if (file || errno != EEXIST) {
            return file;
        }
    }
    return NULL;
}

static bool failed(const char* name) {
    fprintf(stderr, "fes-pack: cannot write %s: %s\n", name, strerror(errno));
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
            fprintf(stderr, "fes-pack: the output %s is the same file as the input %s\n", path,
                    inputs[i]);
            return false;
        }
    }
    if (is_directly_writable(path)) {
        out->file = fopen(path, "wb"); /* Fails for directories. */
        return out->file ? true : failed(path);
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
    (void)failed(path);
    if (out->file) {
        (void)fclose(out->file);
        (void)remove(out->temporary);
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
            (void)remove(out->temporary);
            errno = error;
        }
    }
    if (ok && !written) {
        (void)failed(out->name);
    }
    free(out->temporary);
    free(out->target);
    return ok && written;
}
