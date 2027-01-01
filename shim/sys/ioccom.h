/* ioctl request encoding used by drm.h on non-Linux systems. SPDX-License-Identifier: MIT */
#ifndef APR_SYS_IOCCOM_H
#define APR_SYS_IOCCOM_H
#define APR_IOC(dir, g, n, len) ((unsigned long)((dir) | (((len) & 0x1fffu) << 16) | ((unsigned)(g) << 8) | (n)))
#define _IO(g, n)      APR_IOC(0x20000000u, g, n, 0u)
#define _IOR(g, n, t)  APR_IOC(0x40000000u, g, n, (unsigned)sizeof(t))
#define _IOW(g, n, t)  APR_IOC(0x80000000u, g, n, (unsigned)sizeof(t))
#define _IOWR(g, n, t) APR_IOC(0xC0000000u, g, n, (unsigned)sizeof(t))
#endif
