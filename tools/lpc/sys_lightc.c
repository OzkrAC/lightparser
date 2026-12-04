/*
 * sys_lightc.c — sys.h on lightc, as lpc normally runs: no C library.
 */

#include <lightc/io.h>
#include <lightc/memory.h>
#include <lightc/result.h>
#include <lightc/syscall.h>

#include "sys.h"

bool lpc_sys_read_file(const char *path, const uint8_t **data, size_t *size, const char **why) {
    uint8_t *bytes = NULL;
    lc_result r = lc_file_read_all(path, &bytes, size);
    if (lc_is_err(r)) {
        *why = lc_error_name(r.error);
        return false;
    }
    *data = bytes;
    return true;
}

bool lpc_sys_write(int fd, const void *bytes, size_t length) {
    const uint8_t *p = bytes;
    while (length > 0) {
        lc_sysret n = lc_kernel_write_bytes(fd, p, length);
        if (n == -LC_ERR_INTR) {
            continue;
        }
        if (n <= 0) {
            return false;
        }
        p += n;
        length -= (size_t)n;
    }
    return true;
}

void *lpc_sys_memory(size_t size) {
    /* An arena is one mapping, so pages lpc never touches cost nothing. */
    lc_arena arena = lc_arena_create(size);
    return arena.base;
}

int main(int argc, char **argv, char **envp) {
    (void)envp;
    return lpc_main(argc, argv);
}
