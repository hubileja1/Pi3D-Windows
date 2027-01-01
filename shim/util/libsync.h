/* Shadows Mesa util/libsync.h: sync files are in-process fence values here. SPDX-License-Identifier: MIT */
#ifndef _LIBSYNC_H
#define _LIBSYNC_H
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
int sync_wait(int fd, int timeout_ms);
int sync_merge(const char *name, int fd1, int fd2);
int sync_accumulate(const char *name, int *fd1, int fd2);
bool sync_valid_fd(int fd);
#ifdef __cplusplus
}
#endif
#define validate_fence_fd(fd) do {} while (0)
#endif
