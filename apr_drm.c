/* DRM_V3D ioctl + syncobj semantics for Mesa V3DV, implemented over the D3DKMT
 * winsys. All GPU work goes through one in-order V3D context, so a fence is one
 * monotonic number and an in-fence on already queued work needs no extra wait.
 * SPDX-License-Identifier: MIT */
#include <errno.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "apr_winsys.h"
#include "xf86drm.h"
#include "drm-uapi/v3d_drm.h"
#include "sys/mman.h"
#include "util/libsync.h"
#include "apr_posix.h"

#define ERR(e) (errno = (e), -1)

enum { FD_BASE = 0x4000, FD_MAX = 4096 };
enum fd_kind { FD_FREE = 0, FD_RENDER, FD_PRIMARY, FD_SYNC };

struct fd_entry { enum fd_kind kind; UINT64 fence; };
struct gem_bo   { apr_bo bo; UINT64 last_fence; bool live; };
struct syncobj  { bool live, present; UINT64 fence; }; /* present && fence==0: signaled */
struct zombie   { apr_bo bo; UINT64 fence; struct zombie *next; };

static SRWLOCK lock = SRWLOCK_INIT;
static CONDITION_VARIABLE sync_changed = CONDITION_VARIABLE_INIT;
static apr_device dev;
static unsigned dev_refs;
static struct fd_entry fds[FD_MAX];
static struct gem_bo *bos;
static uint32_t bo_cap;
static struct syncobj *syncs;
static uint32_t sync_cap;
static struct zombie *zombies;
static apr_bo aux;              /* page named in AuxTargetGpuVa, requests a full L2T clean */

static void stat_init(void);
static int stat_mode;

static void lk(void)   { AcquireSRWLockExclusive(&lock); }
static void unlk(void) { ReleaseSRWLockExclusive(&lock); }

static bool debug_on(void)
{
    static int on = -1;
    if (on < 0) on = GetEnvironmentVariableA("APR_DEBUG", NULL, 0) != 0;
    return on;
}
#define DBG(...) do { if (debug_on()) { fprintf(stderr, "apr: " __VA_ARGS__); fflush(stderr); } } while (0)

static int kmt_errno(const char *what, int rc)
{
    fprintf(stderr, "apr: %s failed: rc=%d at %s, NTSTATUS=0x%08lx\n",
            what, rc, dev.where ? dev.where : "?", (unsigned long)dev.status);
    return rc == APR_ERR_TIMEOUT ? ETIME : rc == APR_ERR_ARG ? EINVAL : EIO;
}

/* ---- descriptors ------------------------------------------------------- */

static struct fd_entry *fd_get(int fd)
{
    if (fd < FD_BASE || fd >= FD_BASE + FD_MAX) return NULL;
    struct fd_entry *e = &fds[fd - FD_BASE];
    return e->kind ? e : NULL;
}

static int fd_new(enum fd_kind kind, UINT64 fence)
{
    for (int i = 0; i < FD_MAX; i++)
        if (!fds[i].kind) { fds[i] = (struct fd_entry){ kind, fence }; return FD_BASE + i; }
    return ERR(EMFILE);
}

static void reap(bool all)
{
    const UINT64 done = apr_completed(&dev);
    for (struct zombie **p = &zombies; *p;) {
        struct zombie *z = *p;
        if (all || z->fence <= done) { *p = z->next; apr_bo_destroy(&dev, &z->bo); free(z); }
        else p = &z->next;
    }
}

static void dev_unref(void)
{
    if (--dev_refs) return;
    if (dev.last_fence && !dev.lost) apr_wait(&dev, dev.last_fence, 5000);
    reap(true);
    for (uint32_t i = 1; i < bo_cap; i++) if (bos[i].live) apr_bo_destroy(&dev, &bos[i].bo);
    apr_bo_destroy(&dev, &aux);
    apr_device_close(&dev);
    free(bos); bos = NULL; bo_cap = 0;
    free(syncs); syncs = NULL; sync_cap = 0;
}

int apr_open(const char *path, int flags)
{
    (void)flags;
    enum fd_kind kind;
    if (!strcmp(path, "apr:render")) kind = FD_RENDER;
    else if (!strcmp(path, "apr:primary")) kind = FD_PRIMARY;
    else return ERR(ENOENT);
    lk();
    if (!dev_refs) {
        int rc = apr_device_open(&dev);
        if (!rc) {
            if (stat_mode < 0) stat_init();
            rc = apr_bo_create(&dev, 4096, VC7_TIER_WRITE_COMBINED, &aux);
            if (rc) apr_device_close(&dev);
        }
        if (rc) { int e = kmt_errno("device open", rc); unlk(); return ERR(e); }
    }
    dev_refs++;
    int fd = fd_new(kind, 0);
    if (fd < 0) dev_unref();
    unlk();
    return fd;
}

int apr_close(int fd)
{
    lk();
    struct fd_entry *e = fd_get(fd);
    if (!e) { unlk(); return ERR(EBADF); }
    const enum fd_kind kind = e->kind;
    e->kind = FD_FREE;
    if (kind != FD_SYNC) dev_unref();
    unlk();
    return 0;
}

int apr_dup(int fd)
{
    lk();
    struct fd_entry *e = fd_get(fd);
    const int r = e ? fd_new(e->kind, e->fence) : ERR(EBADF);
    if (r >= 0 && e->kind != FD_SYNC) dev_refs++;
    unlk();
    return r;
}

int apr_fstat(int fd, struct stat *st)
{
    lk();
    struct fd_entry *e = fd_get(fd);
    const enum fd_kind kind = e ? e->kind : FD_FREE;
    unlk();
    if (!kind) return ERR(EBADF);
    memset(st, 0, sizeof(*st));
    st->st_rdev = kind == FD_RENDER ? 0xe280 : 0xe200;
    return 0;
}

/* ---- device discovery -------------------------------------------------- */

static char *dup_str(const char *s) { char *r = malloc(strlen(s) + 1); return r ? strcpy(r, s) : NULL; }

int drmGetDevices2(uint32_t flags, drmDevicePtr devices[], int max)
{
    (void)flags;
    apr_device probe;
    if (!devices || max < 1) return 0;
    if (apr_adapter_open(&probe)) { DBG("no supported adapter (%s)\n", probe.where ? probe.where : "?"); return 0; }
    apr_device_close(&probe);
    drmDevicePtr d = calloc(1, sizeof(*d));
    if (!d) return -ENOMEM;
    d->nodes = calloc(DRM_NODE_MAX, sizeof(char *));
    if (!d->nodes) { free(d); return -ENOMEM; }
    d->nodes[DRM_NODE_PRIMARY] = dup_str("apr:primary");
    d->nodes[DRM_NODE_RENDER] = dup_str("apr:render");
    d->available_nodes = (1 << DRM_NODE_PRIMARY) | (1 << DRM_NODE_RENDER);
    d->bustype = DRM_BUS_PLATFORM;
    devices[0] = d;
    return 1;
}

void drmFreeDevice(drmDevicePtr *d)
{
    if (!d || !*d) return;
    if ((*d)->nodes) for (int i = 0; i < DRM_NODE_MAX; i++) free((*d)->nodes[i]);
    free((*d)->nodes);
    free(*d);
    *d = NULL;
}
void drmFreeDevices(drmDevicePtr devices[], int count) { for (int i = 0; i < count; i++) drmFreeDevice(&devices[i]); }
int drmGetDevice2(int fd, uint32_t flags, drmDevicePtr *d) { (void)fd; return drmGetDevices2(flags, d, 1) == 1 ? 0 : -ENODEV; }
int drmDevicesEqual(drmDevicePtr a, drmDevicePtr b) { return a && b; }   /* one GPU */
int drmIsKMS(int fd) { (void)fd; return 0; }
int drmGetCap(int fd, uint64_t cap, uint64_t *value) { (void)fd; (void)cap; *value = 0; return 0; }

drmVersionPtr drmGetVersion(int fd)
{
    lk();
    const bool ok = fd_get(fd) != NULL;
    unlk();
    if (!ok) { errno = EBADF; return NULL; }
    drmVersionPtr v = calloc(1, sizeof(*v));
    if (!v) return NULL;
    v->version_major = 1;
    v->name = dup_str("v3d");
    v->desc = dup_str("APR D3DKMT winsys over vc7km");
    return v;
}
void drmFreeVersion(drmVersionPtr v) { if (v) { free(v->name); free(v->date); free(v->desc); free(v); } }

/* No cross-process sharing exists in this port. */
int drmPrimeHandleToFD(int fd, uint32_t h, uint32_t f, int *out) { (void)fd; (void)h; (void)f; *out = -1; return ERR(ENOSYS); }
int drmPrimeFDToHandle(int fd, int p, uint32_t *h) { (void)fd; (void)p; *h = 0; return ERR(ENOSYS); }

/* ---- buffer objects ---------------------------------------------------- */

static struct gem_bo *bo_get(uint32_t h) { return h && h < bo_cap && bos[h].live ? &bos[h] : NULL; }

static int bo_create(struct drm_v3d_create_bo *c)
{
    uint32_t h = 1;
    while (h < bo_cap && bos[h].live) h++;
    if (h >= bo_cap) {
        const uint32_t cap = bo_cap ? bo_cap * 2 : 256;
        struct gem_bo *n = realloc(bos, cap * sizeof(*n));
        if (!n) return ENOMEM;
        memset(n + bo_cap, 0, (cap - bo_cap) * sizeof(*n));
        if (!bo_cap) h = 1;
        bos = n; bo_cap = cap;
    }
    reap(false);
    /* flags == 1: window buffer that only the GPU writes and only the CPU reads. */
    int rc = apr_bo_create(&dev, c->size, c->flags ? VC7_TIER_CACHED_READBACK : VC7_TIER_WRITE_COMBINED, &bos[h].bo);
    if (rc) { kmt_errno("CREATE_BO", rc); return ENOMEM; }
    bos[h].live = true;
    bos[h].last_fence = 0;
    c->handle = h;
    c->offset = bos[h].bo.va;
    DBG("bo %u size %u va %08x\n", h, c->size, c->offset);
    return 0;
}

static int bo_close(uint32_t h)
{
    struct gem_bo *b = bo_get(h);
    if (!b) return EINVAL;
    if (b->last_fence > apr_completed(&dev)) {
        struct zombie *z = malloc(sizeof(*z));
        if (z) { *z = (struct zombie){ b->bo, b->last_fence, zombies }; zombies = z; b->live = false; return 0; }
        apr_wait(&dev, b->last_fence, 10000);
    }
    apr_bo_destroy(&dev, &b->bo);
    b->live = false;
    return 0;
}

int drmCloseBufferHandle(int fd, uint32_t h)
{
    (void)fd;
    lk(); int e = bo_close(h); unlk();
    return e ? ERR(e) : 0;
}

static void *bo_cpu(struct gem_bo *b) { return b && apr_bo_map(&dev, &b->bo) == APR_OK ? b->bo.map : NULL; }

void *apr_mmap(void *addr, size_t len, int prot, int flags, int fd, uint64_t offset)
{
    (void)addr; (void)prot; (void)flags; (void)fd;
    lk();
    struct gem_bo *b = bo_get((uint32_t)(offset >> 12));
    void *p = b && len <= b->bo.size ? bo_cpu(b) : NULL;
    unlk();
    if (!p) { errno = EINVAL; return MAP_FAILED; }
    return p;
}
/* The mapping is persistent and ends with the BO. */
int apr_munmap(void *addr, size_t len) { (void)addr; (void)len; return 0; }

/* Used by wsi_apr_win32.c. */
int apr_cpu_cache_sync(void *p, uint64_t size)
{
    lk();
    int rc = apr_cache_sync(&dev, p, size);
    if (rc) kmt_errno("cache sync", rc);
    unlk();
    return rc;
}

/* ---- fences ------------------------------------------------------------ */

static uint64_t now_ns(void)
{
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (uint64_t)(c.QuadPart / f.QuadPart) * 1000000000ull +
           (uint64_t)(c.QuadPart % f.QuadPart) * 1000000000ull / f.QuadPart;
}

/* Called without the lock. abs_ns uses the now_ns() clock. Returns 0 or errno. */
static int fence_wait(UINT64 fence, uint64_t abs_ns)
{
    for (;;) {
        if (!fence || apr_completed(&dev) >= fence) return 0;
        if (dev.lost) return EIO;
        const uint64_t now = now_ns();
        if (now >= abs_ns) return ETIME;
        uint64_t ms = (abs_ns - now + 999999) / 1000000;
        if (ms > 2000) ms = 2000;
        int rc = apr_wait(&dev, fence, (DWORD)ms);
        if (rc == APR_ERR_TIMEOUT) continue;
        if (rc) return kmt_errno("fence wait", rc);
    }
}

static struct syncobj *sync_get(uint32_t h) { return h && h < sync_cap && syncs[h].live ? &syncs[h] : NULL; }
static void sync_set(struct syncobj *s, UINT64 fence) { s->present = true; s->fence = fence; }

int drmSyncobjCreate(int fd, uint32_t flags, uint32_t *handle)
{
    (void)fd;
    lk();
    uint32_t h = 1;
    while (h < sync_cap && syncs[h].live) h++;
    if (h >= sync_cap) {
        const uint32_t cap = sync_cap ? sync_cap * 2 : 256;
        struct syncobj *n = realloc(syncs, cap * sizeof(*n));
        if (!n) { unlk(); return ERR(ENOMEM); }
        memset(n + sync_cap, 0, (cap - sync_cap) * sizeof(*n));
        syncs = n; sync_cap = cap;
    }
    syncs[h] = (struct syncobj){ .live = true, .present = (flags & DRM_SYNCOBJ_CREATE_SIGNALED) != 0 };
    *handle = h;
    unlk();
    return 0;
}

int drmSyncobjDestroy(int fd, uint32_t h)
{
    (void)fd;
    lk();
    struct syncobj *s = sync_get(h);
    if (s) s->live = false;
    unlk();
    return s ? 0 : ERR(EINVAL);
}

static int sync_each(const uint32_t *handles, uint32_t count, bool present)
{
    int e = 0;
    lk();
    for (uint32_t i = 0; i < count; i++) {
        struct syncobj *s = sync_get(handles[i]);
        if (!s) { e = ENOENT; break; }
        s->present = present;
        s->fence = 0;
    }
    unlk();
    WakeAllConditionVariable(&sync_changed);
    return e ? ERR(e) : 0;
}
int drmSyncobjReset(int fd, const uint32_t *h, uint32_t n)  { (void)fd; return sync_each(h, n, false); }
int drmSyncobjSignal(int fd, const uint32_t *h, uint32_t n) { (void)fd; return sync_each(h, n, true); }

int drmSyncobjExportSyncFile(int fd, uint32_t h, int *out)
{
    (void)fd;
    lk();
    struct syncobj *s = sync_get(h);
    int r = s && s->present ? fd_new(FD_SYNC, s->fence) : ERR(EINVAL);
    unlk();
    if (r < 0) return -1;
    *out = r;
    return 0;
}

int drmSyncobjImportSyncFile(int fd, uint32_t h, int file)
{
    (void)fd;
    lk();
    struct syncobj *s = sync_get(h);
    struct fd_entry *e = fd_get(file);
    const bool ok = s && e && e->kind == FD_SYNC;
    if (ok) sync_set(s, e->fence);
    unlk();
    WakeAllConditionVariable(&sync_changed);
    return ok ? 0 : ERR(EINVAL);
}

int drmSyncobjWait(int fd, uint32_t *handles, unsigned count, int64_t timeout_nsec,
                   unsigned flags, uint32_t *first)
{
    (void)fd;
    const bool all = flags & DRM_SYNCOBJ_WAIT_FLAGS_WAIT_ALL;
    const uint64_t deadline = timeout_nsec < 0 ? 0 : (uint64_t)timeout_nsec;
    lk();
    for (;;) {
        UINT64 max = 0, min = UINT64_MAX;
        unsigned missing = 0;
        const UINT64 done = apr_completed(&dev);
        for (unsigned i = 0; i < count; i++) {
            struct syncobj *s = sync_get(handles[i]);
            if (!s) { unlk(); return ERR(ENOENT); }
            if (!s->present) { missing++; continue; }
            if (!all && s->fence <= done) { if (first) *first = i; unlk(); return 0; }
            if (s->fence > max) max = s->fence;
            if (s->fence < min) min = s->fence;
        }
        if (missing && !(flags & DRM_SYNCOBJ_WAIT_FLAGS_WAIT_FOR_SUBMIT)) { unlk(); return ERR(EINVAL); }
        if (all && !missing && max <= done) { unlk(); return 0; }
        const uint64_t now = now_ns();
        if (missing && dev.lost) { unlk(); return ERR(EIO); }      /* the job was refused and will never signal */
        if (now >= deadline) { unlk(); return ERR(ETIME); }
        uint64_t ms = (deadline - now + 999999) / 1000000;
        if (missing && (all || min == UINT64_MAX)) {
            /* Nothing to wait for on the GPU until another thread submits or signals. */
            SleepConditionVariableSRW(&sync_changed, &lock, ms > 1000 ? 1000 : (DWORD)ms, 0);
            continue;
        }
        /* With unsubmitted syncobjs a CPU signal may still win, so wake up regularly. */
        const uint64_t slice = missing && deadline - now > 1000000 ? now + 1000000 : deadline;
        unlk();
        const int e = fence_wait(all ? max : min, slice);
        if (e && e != ETIME) return ERR(e);
        lk();
    }
}

/* Vulkan timelines use Mesa's emulation, external handles are not offered. */
int drmSyncobjHandleToFD(int fd, uint32_t h, int *o) { (void)fd; (void)h; *o = -1; return ERR(ENOSYS); }
int drmSyncobjFDToHandle(int fd, int o, uint32_t *h) { (void)fd; (void)o; *h = 0; return ERR(ENOSYS); }
int drmSyncobjTimelineSignal(int fd, const uint32_t *h, uint64_t *p, uint32_t n) { (void)fd; (void)h; (void)p; (void)n; return ERR(ENOSYS); }
int drmSyncobjTimelineWait(int fd, uint32_t *h, uint64_t *p, unsigned n, int64_t t, unsigned f, uint32_t *o)
{ (void)fd; (void)h; (void)p; (void)n; (void)t; (void)f; (void)o; return ERR(ENOSYS); }
int drmSyncobjQuery2(int fd, uint32_t *h, uint64_t *p, uint32_t n, uint32_t f) { (void)fd; (void)h; (void)p; (void)n; (void)f; return ERR(ENOSYS); }
int drmSyncobjTransfer(int fd, uint32_t d, uint64_t dp, uint32_t s, uint64_t sp, uint32_t f)
{ (void)fd; (void)d; (void)dp; (void)s; (void)sp; (void)f; return ERR(ENOSYS); }

bool sync_valid_fd(int fd)
{
    lk();
    struct fd_entry *e = fd_get(fd);
    const bool ok = e && e->kind == FD_SYNC;
    unlk();
    return ok;
}

int sync_merge(const char *name, int a, int b)
{
    (void)name;
    lk();
    struct fd_entry *x = fd_get(a), *y = fd_get(b);
    int r = x && y && x->kind == FD_SYNC && y->kind == FD_SYNC
          ? fd_new(FD_SYNC, x->fence > y->fence ? x->fence : y->fence) : ERR(EINVAL);
    unlk();
    return r;
}

int sync_accumulate(const char *name, int *a, int b)
{
    const int r = sync_merge(name, *a < 0 ? b : *a, b);
    if (r < 0) return r;
    if (*a >= 0) apr_close(*a);
    *a = r;
    return 0;
}

int sync_wait(int fd, int timeout_ms)
{
    lk();
    struct fd_entry *e = fd_get(fd);
    const bool ok = e && e->kind == FD_SYNC;
    const UINT64 fence = ok ? e->fence : 0;
    unlk();
    if (!ok) return ERR(EINVAL);
    const int r = fence_wait(fence, timeout_ms < 0 ? UINT64_MAX : now_ns() + (uint64_t)timeout_ms * 1000000ull);
    return r ? ERR(r) : 0;
}

/* ---- submission (lock held) -------------------------------------------- */

#define PTR(t, v) ((t *)(uintptr_t)(v))

struct exts {
    struct drm_v3d_multi_sync *sync;
    struct drm_v3d_extension *cpu;
    uint32_t in[2], out;            /* plain handles of the older interface, used by the OpenGL driver */
};

static int parse_exts(uint32_t flags, uint64_t ptr, struct exts *x)
{
    memset(x, 0, sizeof(*x));
    if (!(flags & DRM_V3D_SUBMIT_EXTENSION)) return 0;
    for (struct drm_v3d_extension *e = PTR(struct drm_v3d_extension, ptr); e; e = PTR(struct drm_v3d_extension, e->next)) {
        if (e->id == DRM_V3D_EXT_ID_MULTI_SYNC) x->sync = (struct drm_v3d_multi_sync *)e;
        else if (e->id <= DRM_V3D_EXT_ID_CPU_COPY_TIMESTAMP_QUERY) x->cpu = e;
        else return ENOSYS;                         /* performance monitors */
    }
    return 0;
}

/* Every wait must name queued or signaled work, as in the Linux driver. */
static int in_fence(const struct exts *x, UINT64 *max)
{
    *max = 0;
    for (int i = 0; i < 2 && !x->sync; i++) {
        struct syncobj *o = x->in[i] ? sync_get(x->in[i]) : NULL;
        if (x->in[i] && (!o || !o->present)) return EINVAL;
        if (o && o->fence > *max) *max = o->fence;
    }
    if (!x->sync) return 0;
    const struct drm_v3d_sem *s = PTR(struct drm_v3d_sem, x->sync->in_syncs);
    for (uint32_t i = 0; i < x->sync->in_sync_count; i++) {
        struct syncobj *o = sync_get(s[i].handle);
        if (!o || !o->present) return EINVAL;
        if (o->fence > *max) *max = o->fence;
    }
    return 0;
}

static void out_fence(const struct exts *x, UINT64 fence)
{
    if (!x->sync) {
        struct syncobj *o = x->out ? sync_get(x->out) : NULL;
        if (o) { sync_set(o, fence); WakeAllConditionVariable(&sync_changed); }
        return;
    }
    const struct drm_v3d_sem *s = PTR(struct drm_v3d_sem, x->sync->out_syncs);
    for (uint32_t i = 0; i < x->sync->out_sync_count; i++) {
        struct syncobj *o = sync_get(s[i].handle);
        if (o) sync_set(o, fence);
    }
    WakeAllConditionVariable(&sync_changed);
}

/* ---- statistics ----------------------------------------------------------
 * APR_STATS=FILE   frame rate and jobs per frame, one line every 5 s
 * APR_PROFILE=1    also waits for every job and lists GPU time by kind of job.
 *                  Waiting slows the application; compare the kinds, not the fps. */
struct job_stat { char name[160]; unsigned jobs; double ms; };
static struct job_stat stats[256];
static unsigned stat_count, stat_frames, stat_jobs;
static LONGLONG stat_start;
static FILE *stat_file;
static int stat_mode = -1;      /* 0 off, 1 rate, 2 profile */
static __thread char job_name[160];

void apr_job_label(const char *fmt, ...)
{
    if (stat_mode < 2) return;
    va_list a;
    va_start(a, fmt);
    vsnprintf(job_name, sizeof(job_name), fmt, a);
    va_end(a);
}

static LONGLONG ticks(void) { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }
static double tick_ms(LONGLONG d) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return d * 1000.0 / f.QuadPart; }

static void stat_init(void)
{
    char path[MAX_PATH];
    stat_mode = 0;
    if (!GetEnvironmentVariableA("APR_STATS", path, sizeof(path))) return;
    stat_file = fopen(path, "w");
    if (stat_file) stat_mode = GetEnvironmentVariableA("APR_PROFILE", NULL, 0) ? 2 : 1;
    stat_start = ticks();
}

static void stat_job(double ms)
{
    unsigned i = 0;
    while (i < stat_count && strcmp(stats[i].name, job_name)) i++;
    if (stat_frames == 1) fprintf(stat_file, "    %6.2f ms %s\n", ms, job_name);      /* one frame in order */
    if (i == 256) return;
    if (i == stat_count) { stats[i] = (struct job_stat){ .jobs = 0 }; strcpy(stats[stat_count++].name, job_name); }
    stats[i].jobs++;
    stats[i].ms += ms;
    job_name[0] = 0;
}

static int stat_cmp(const void *a, const void *b)
{
    const double x = ((const struct job_stat *)a)->ms, y = ((const struct job_stat *)b)->ms;
    return (x < y) - (x > y);
}

void apr_shader_stats(const char *line)
{
    if (stat_mode < 2) return;
    lk();
    fprintf(stat_file, "shader %s\n", line);
    unlk();
}

/* Called once per presented frame by wsi_apr_win32.c. */
void apr_stat_frame(void)
{
    if (stat_mode < 1) return;
    lk();
    stat_frames++;
    const double ms = tick_ms(ticks() - stat_start);
    if (ms >= 5000) {
        fprintf(stat_file, "%.1f fps, %.1f jobs per frame\n", stat_frames * 1000 / ms, (double)stat_jobs / stat_frames);
        qsort(stats, stat_count, sizeof(stats[0]), stat_cmp);
        for (unsigned i = 0; i < stat_count; i++)
            fprintf(stat_file, "  %7.2f ms  %6.2f jobs  %s\n", stats[i].ms / stat_frames, (double)stats[i].jobs / stat_frames, stats[i].name);
        fflush(stat_file);
        stat_count = stat_frames = stat_jobs = 0;
        stat_start = ticks();
    }
    unlk();
}

static int submit(const vc7_cmd_packet *p, uint64_t handles, uint32_t count, UINT64 *fence)
{
    const uint32_t *h = PTR(uint32_t, handles);
    for (uint32_t i = 0; i < count; i++) if (!bo_get(h[i])) return EINVAL;
    /* Dry run: validate and log everything, send nothing. */
    if (GetEnvironmentVariableA("APR_DRY_RUN", NULL, 0)) { *fence = 0; return 0; }
    const LONGLONG t = stat_mode == 2 ? ticks() : 0;
    int rc = apr_submit(&dev, p, 1, fence);
    if (rc) {
        if ((uint32_t)dev.status == 0xC00000E8u)
            fprintf(stderr, "apr: vc7km refused the job. If every new program gets this, its page table map "
                            "is full and only a restart of Windows helps.\n");
        WakeAllConditionVariable(&sync_changed);      /* nobody will signal what this job should have */
        return kmt_errno("submit", rc);
    }
    stat_jobs++;
    if (stat_mode == 2) { apr_wait(&dev, *fence, 10000); stat_job(tick_ms(ticks() - t)); }
    for (uint32_t i = 0; i < count; i++) bos[h[i]].last_fence = *fence;
    return 0;
}

/* End of the BO from this list that contains va, or 0. */
static uint32_t bo_end(uint64_t handles, uint32_t count, uint32_t va)
{
    const uint32_t *h = PTR(uint32_t, handles);
    for (uint32_t i = 0; i < count; i++) {
        struct gem_bo *b = bo_get(h[i]);
        if (b && va >= b->bo.va && va < b->bo.va + b->bo.size) return (uint32_t)(b->bo.va + b->bo.size);
    }
    return 0;
}

static int submit_cl(struct drm_v3d_submit_cl *a)
{
    struct exts x;
    UINT64 in, fence;
    int e = parse_exts(a->flags, a->extensions, &x);
    x.in[0] = a->in_sync_bcl; x.in[1] = a->in_sync_rcl; x.out = a->out_sync;
    if (!e) e = in_fence(&x, &in);
    if (e) return e;
    if (a->perfmon_id) return ENOSYS;

    const uint64_t h = a->bo_handles;
    const uint32_t n = a->bo_handle_count;
    const bool bin = a->bcl_start != a->bcl_end;
    const uint32_t bend = bin ? bo_end(h, n, a->bcl_start) : 0, rend = bo_end(h, n, a->rcl_start);
    const uint32_t qend = a->qma ? bo_end(h, n, a->qma) : 0, tend = a->qts ? bo_end(h, n, a->qts) : 0;
    /* Each range must sit inside one BO of this job. The CLE also prefetches
     * up to 1024 bytes past the end, V3DV reserves that tail in every CL BO. */
    if ((bin && (!bend || a->bcl_end <= a->bcl_start || a->bcl_end + 1024 > bend)) ||
        !rend || a->rcl_end <= a->rcl_start || a->rcl_end + 1024 > rend ||
        (a->qma && (!qend || !a->qms || a->qms > qend - a->qma)) ||
        (a->qts && (!tend || (a->qts & 63))) || (bin && (!a->qma || !a->qts))) {
        fprintf(stderr, "apr: rejected CL job bcl %08x..%08x/%08x rcl %08x..%08x/%08x qma %08x+%x qts %08x\n",
                a->bcl_start, a->bcl_end, bend, a->rcl_start, a->rcl_end, rend, a->qma, a->qms, a->qts);
        return EINVAL;
    }
    vc7_cmd_packet p = { .opcode = VC7_CMD_CL_SUBMIT, .size = sizeof(p) };
    if (bin) { p.cl.bcl_start = a->bcl_start; p.cl.bcl_end = a->bcl_end; }
    p.cl.rcl_start = a->rcl_start;
    p.cl.rcl_end = a->rcl_end;
    p.cl.qma = a->qma;
    p.cl.qms = a->qma ? a->qms : 0;
    p.cl.qts = a->qts;
    p.cl.qts_bytes = a->qts ? tend - a->qts : 0;
    p.cl.aux_target = aux.va;
    e = submit(&p, h, n, &fence);
    if (e) return e;
    DBG("CL bcl %08x..%08x rcl %08x..%08x fence %llu\n", a->bcl_start, a->bcl_end, a->rcl_start, a->rcl_end,
        (unsigned long long)fence);
    out_fence(&x, fence);
    return 0;
}

static int submit_csd_packet(const struct drm_v3d_submit_csd *a, UINT64 *fence)
{
    if (a->perfmon_id) return ENOSYS;
    const uint32_t shader = a->cfg[5] & ~7u, end = bo_end(a->bo_handles, a->bo_handle_count, shader);
    if (!end) return EINVAL;
    vc7_cmd_packet p = { .opcode = VC7_CMD_CSD_DISPATCH, .size = sizeof(p) };
    memcpy(p.csd.cfg, a->cfg, sizeof(a->cfg));      /* CFG7 stays 0 */
    p.csd.shader = shader;
    p.csd.shader_bytes = end - shader;
    return submit(&p, a->bo_handles, a->bo_handle_count, fence);
}

static int submit_csd(struct drm_v3d_submit_csd *a)
{
    struct exts x;
    UINT64 in, fence;
    int e = parse_exts(a->flags, a->extensions, &x);
    x.in[0] = a->in_sync; x.out = a->out_sync;
    if (!e) e = in_fence(&x, &in);
    if (!e) e = submit_csd_packet(a, &fence);
    if (e) return e;
    DBG("CSD shader %08x fence %llu\n", a->cfg[5] & ~7u, (unsigned long long)fence);
    out_fence(&x, fence);
    return 0;
}

static int cpu_indirect_csd(struct drm_v3d_indirect_csd *c, struct gem_bo *args, UINT64 *fence)
{
    uint8_t *base = bo_cpu(args);
    struct gem_bo *ind = bo_get(c->indirect);
    uint32_t *uniforms = bo_cpu(ind);
    if (!base || !uniforms || c->offset + 12ull > args->bo.size) return EINVAL;
    uint32_t wg[3];
    memcpy(wg, base + c->offset, sizeof(wg));
    if (!wg[0] || !wg[1] || !wg[2]) return 0;       /* empty dispatch */
    struct drm_v3d_submit_csd s = c->submit;
    for (int i = 0; i < 3; i++) s.cfg[i] = wg[i] << 16;
    const uint32_t batches = (c->wg_size + 15) / 16 * (wg[0] * wg[1] * wg[2]);
    const uint32_t rev = (dev.info.hub_ident[3] >> 8) & 0xff;
    s.cfg[4] = rev < 6 ? batches - 1 : batches;     /* changed in V3D 7.1.6 */
    for (int i = 0; i < 3; i++) {
        const uint32_t o = c->wg_uniform_offsets[i];
        if (o == 0xffffffffu) continue;
        if ((uint64_t)o * 4 + 4 > ind->bo.size) return EINVAL;
        uniforms[o] = wg[i];
    }
    return submit_csd_packet(&s, fence);
}

static void store(uint8_t *dst, unsigned idx, uint64_t v, bool wide)
{
    if (wide) memcpy(dst + idx * 8, &v, 8);
    else { uint32_t w = (uint32_t)v; memcpy(dst + idx * 4, &w, 4); }
}

/* CPU jobs run synchronously: wait for the in-fences, then do the work here. */
static int submit_cpu(struct drm_v3d_submit_cpu *a)
{
    struct exts x;
    UINT64 in, fence = 0;
    int e = parse_exts(a->flags, a->extensions, &x);
    if (!e) e = in_fence(&x, &in);
    if (!e && !x.cpu) e = EINVAL;
    if (e) return e;
    unlk();
    e = fence_wait(in, UINT64_MAX);
    lk();
    if (e) return e;

    const uint32_t *h = PTR(uint32_t, a->bo_handles);
    struct gem_bo *b0 = a->bo_handle_count > 0 ? bo_get(h[0]) : NULL;
    struct gem_bo *b1 = a->bo_handle_count > 1 ? bo_get(h[1]) : NULL;
    uint8_t *m0 = bo_cpu(b0);
    if (!m0) return EINVAL;

    switch (x.cpu->id) {
    case DRM_V3D_EXT_ID_CPU_INDIRECT_CSD:
        e = cpu_indirect_csd((struct drm_v3d_indirect_csd *)x.cpu, b0, &fence);
        break;
    case DRM_V3D_EXT_ID_CPU_TIMESTAMP_QUERY: {
        struct drm_v3d_timestamp_query *q = (void *)x.cpu;
        const uint32_t *off = PTR(uint32_t, q->offsets), *s = PTR(uint32_t, q->syncs);
        for (uint32_t i = 0; i < q->count; i++) {
            struct syncobj *o = sync_get(s[i]);
            if (!o || off[i] + 8ull > b0->bo.size) return EINVAL;
            const uint64_t t = i ? 0 : now_ns();
            memcpy(m0 + off[i], &t, 8);
            sync_set(o, 0);
        }
        break;
    }
    case DRM_V3D_EXT_ID_CPU_RESET_TIMESTAMP_QUERY: {
        struct drm_v3d_reset_timestamp_query *q = (void *)x.cpu;
        const uint32_t *s = PTR(uint32_t, q->syncs);
        if (q->offset + 8ull * q->count > b0->bo.size) return EINVAL;
        memset(m0 + q->offset, 0, 8ull * q->count);
        for (uint32_t i = 0; i < q->count; i++) {
            struct syncobj *o = sync_get(s[i]);
            if (!o) return EINVAL;
            o->present = false;
        }
        break;
    }
    case DRM_V3D_EXT_ID_CPU_COPY_TIMESTAMP_QUERY: {
        struct drm_v3d_copy_timestamp_query *q = (void *)x.cpu;
        const uint32_t *off = PTR(uint32_t, q->offsets), *s = PTR(uint32_t, q->syncs);
        const uint8_t *src = bo_cpu(b1);
        const uint64_t elem = (q->do_64bit ? 8 : 4) * (q->availability_bit ? 2 : 1);
        if (!src) return EINVAL;
        for (uint32_t i = 0; i < q->count; i++) {
            struct syncobj *o = sync_get(s[i]);
            const uint64_t at = q->offset + (uint64_t)i * q->stride;
            if (!o || off[i] + 8ull > b1->bo.size || at + elem > b0->bo.size) return EINVAL;
            const bool ready = o->present && o->fence <= apr_completed(&dev);
            uint64_t v;
            memcpy(&v, src + off[i], 8);
            if (ready || q->do_partial) store(m0 + at, 0, v, q->do_64bit);
            if (q->availability_bit) store(m0 + at, 1, ready, q->do_64bit);
        }
        break;
    }
    default:
        return ENOSYS;
    }
    if (e) return e;
    out_fence(&x, fence);
    return 0;
}

static int get_param(struct drm_v3d_get_param *p)
{
    const vc7_adapter_info *n = &dev.info;
    switch (p->param) {
    case DRM_V3D_PARAM_V3D_HUB_IDENT1: p->value = n->hub_ident[1]; return 0;
    case DRM_V3D_PARAM_V3D_HUB_IDENT2: p->value = n->hub_ident[2]; return 0;
    case DRM_V3D_PARAM_V3D_HUB_IDENT3: p->value = n->hub_ident[3]; return 0;
    case DRM_V3D_PARAM_V3D_CORE0_IDENT0: p->value = n->core0_ident[0]; return 0;
    case DRM_V3D_PARAM_V3D_CORE0_IDENT1: p->value = n->core0_ident[1]; return 0;
    case DRM_V3D_PARAM_V3D_CORE0_IDENT2: p->value = n->core0_ident[2]; return 0;
    case DRM_V3D_PARAM_SUPPORTS_CSD: p->value = (n->features & VC7_FEAT_V3D_71_CSD) != 0; return 0;
    case DRM_V3D_PARAM_SUPPORTS_TFU: p->value = 0; return 0;    /* see mesa_patches.py */
    case DRM_V3D_PARAM_SUPPORTS_CACHE_FLUSH:
    case DRM_V3D_PARAM_SUPPORTS_MULTISYNC_EXT:
    case DRM_V3D_PARAM_SUPPORTS_CPU_QUEUE: p->value = 1; return 0;
    case DRM_V3D_PARAM_SUPPORTS_PERFMON:
    case DRM_V3D_PARAM_SUPPORTS_SUPER_PAGES: p->value = 0; return 0;
    default: return EINVAL;
    }
}

int drmIoctl(int fd, unsigned long req, void *arg)
{
    int e;
    if (!arg) return ERR(EFAULT);
    lk();
    struct fd_entry *f = fd_get(fd);
    if (!f || f->kind == FD_SYNC) { unlk(); return ERR(EBADF); }
    switch (req) {
    case DRM_IOCTL_V3D_GET_PARAM: e = get_param(arg); break;
    case DRM_IOCTL_V3D_CREATE_BO: e = bo_create(arg); break;
    case DRM_IOCTL_V3D_MMAP_BO: {
        struct drm_v3d_mmap_bo *m = arg;
        e = bo_get(m->handle) ? 0 : ENOENT;
        m->offset = (uint64_t)m->handle << 12;
        break;
    }
    case DRM_IOCTL_V3D_GET_BO_OFFSET: {
        struct drm_v3d_get_bo_offset *o = arg;
        struct gem_bo *b = bo_get(o->handle);
        e = b ? 0 : ENOENT;
        if (b) o->offset = b->bo.va;
        break;
    }
    case DRM_IOCTL_V3D_WAIT_BO: {
        struct drm_v3d_wait_bo *w = arg;
        struct gem_bo *b = bo_get(w->handle);
        if (!b) { e = ENOENT; break; }
        const UINT64 fence = b->last_fence;
        const uint64_t now = now_ns();
        unlk();
        e = fence_wait(fence, w->timeout_ns > UINT64_MAX - now ? UINT64_MAX : now + w->timeout_ns);
        return e ? ERR(e) : 0;
    }
    case DRM_IOCTL_GEM_CLOSE: e = bo_close(((struct drm_gem_close *)arg)->handle); break;
    case DRM_IOCTL_V3D_SUBMIT_CL: e = submit_cl(arg); break;
    case DRM_IOCTL_V3D_SUBMIT_CSD: e = submit_csd(arg); break;
    case DRM_IOCTL_V3D_SUBMIT_CPU: e = submit_cpu(arg); break;
    default: e = ENOSYS; break;
    }
    unlk();
    return e ? ERR(e) : 0;
}
