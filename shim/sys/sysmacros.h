#ifndef APR_SYSMACROS_H
#define APR_SYSMACROS_H
#define major(d) ((unsigned)(d) >> 8)
#define minor(d) ((unsigned)(d) & 0xff)
#define makedev(a, b) (((a) << 8) | (b))
#endif
