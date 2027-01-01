/* Force-included into the Mesa files that handle DRM file descriptors.
 * Redirects fd calls to the descriptor table in apr_drm.c. SPDX-License-Identifier: MIT */
#ifndef APR_POSIX_H
#define APR_POSIX_H
#include <fcntl.h>
#include <io.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/types.h>
#include <unistd.h>
#ifndef O_CLOEXEC
#define O_CLOEXEC 0
#endif
#ifdef __cplusplus
extern "C" {
#endif
int apr_open(const char *path, int flags);
void apr_shader_stats(const char *line);
void apr_job_label(const char *fmt, ...);      /* apr_drm.c, for APR_PROFILE */
int apr_close(int fd);
int apr_dup(int fd);
int apr_fstat(int fd, struct stat *st);
#ifdef __cplusplus
}
#endif
#undef open
#undef close
#undef fstat
#define open(path, flags) apr_open(path, flags)
#define close(fd) apr_close(fd)
#define fstat(fd, st) apr_fstat(fd, st)
#endif
