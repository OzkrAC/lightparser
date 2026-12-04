/*
 * sys.h — the little lpc's main needs of the system: reading a file,
 * writing to an fd, and one block of memory.
 *
 * sys_lightc.c gives them on lightc, as lpc normally runs. sys_hosted.c
 * gives them on the C library, for the hosted mode, where lpc runs under
 * AddressSanitizer and UndefinedBehaviorSanitizer. Each also defines main,
 * which calls lpc_main. The library (lpc.h) uses none of this.
 */

#ifndef LPC_SYS_H
#define LPC_SYS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Read the whole file at `path`. On failure, `why` says why, in a word or
 * two such as ENOENT. The bytes stay valid until the process exits. */
bool lpc_sys_read_file(const char *path, const uint8_t **data, size_t *size, const char **why);

/* Write all `length` bytes to `fd`. False if a write failed. */
bool lpc_sys_write(int fd, const void *bytes, size_t length);

/* `size` bytes of zeroed memory, valid until the process exits, or NULL. */
void *lpc_sys_memory(size_t size);

/* lpc's command line: main.c. */
int lpc_main(int argc, char **argv);

#endif /* LPC_SYS_H */
