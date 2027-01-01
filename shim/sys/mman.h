/* mmap of GEM objects only: returns the persistent D3DKMTLock2 mapping. SPDX-License-Identifier: MIT */
#ifndef APR_SYS_MMAN_H
#define APR_SYS_MMAN_H
#include <stddef.h>
#include <stdint.h>
#define PROT_READ 1
#define PROT_WRITE 2
#define MAP_SHARED 1
#define MAP_FAILED ((void *)-1)
#ifdef __cplusplus
extern "C" {
#endif
void *apr_mmap(void *addr, size_t len, int prot, int flags, int fd, uint64_t offset);
int apr_munmap(void *addr, size_t len);
#ifdef __cplusplus
}
#endif
#define mmap apr_mmap
#define munmap apr_munmap
#endif
