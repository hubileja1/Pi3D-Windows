#define COBJMACROS
#include "apr_winsys.h"
#include <dxgi.h>
#include <string.h>

#define KMT_FUNCS(X) \
    X(OpenAdapterFromLuid, KOpenAdapterFromLuid) \
    X(CloseAdapter, const KCloseAdapter) \
    X(QueryAdapterInfo, const KQueryAdapterInfo) \
    X(CreateDevice, KCreateDevice) \
    X(DestroyDevice, const KDestroyDevice) \
    X(CreatePagingQueue, KCreatePagingQueue) \
    X(DestroyPagingQueue, KDestroyPagingQueue) \
    X(CreateContextVirtual, KCreateContextVirtual) \
    X(DestroyContext, const KDestroyContext) \
    X(CreateSynchronizationObject2, KCreateSync2) \
    X(DestroySynchronizationObject, const KDestroySync) \
    X(CreateAllocation2, KCreateAllocation) \
    X(DestroyAllocation2, const KDestroyAllocation2) \
    X(MakeResident, KMakeResident) \
    X(MapGpuVirtualAddress, KMapGpuVa) \
    X(Lock2, KLock2) \
    X(Unlock2, const KUnlock2) \
    X(SubmitCommand, const KSubmitCommand) \
    X(SignalSynchronizationObjectFromGpu2, const KSignalFromGpu2) \
    X(WaitForSynchronizationObjectFromCpu, const KWaitFromCpu) \
    X(Escape, const KEscape)

static struct {
#define X(n, t) KNTSTATUS (WINAPI *n)(t *);
    KMT_FUNCS(X)
#undef X
} kmt;
static INIT_ONCE kmt_once = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK kmt_load(PINIT_ONCE o, PVOID p, PVOID *c)
{
    (void)o; (void)p; (void)c;
    HMODULE lib = LoadLibraryExW(L"gdi32.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!lib) return FALSE;
#define X(n, t) *(FARPROC *)&kmt.n = GetProcAddress(lib, "D3DKMT" #n); if (!kmt.n) return FALSE;
    KMT_FUNCS(X)
#undef X
    return TRUE;
}

static int fail(apr_device *d, const char *where, KNTSTATUS st)
{
    d->where = where;
    d->status = st;
    return APR_ERR_KMT;
}

/* Ordering point between CPU writes to WC/cached memory and the kernel call. */
static inline void publish(void)
{
#ifdef __aarch64__
    __asm__ volatile("dsb sy" ::: "memory");
#else
    __asm__ volatile("mfence" ::: "memory");      /* x64 under emulation becomes a full ARM barrier */
#endif
}

static int wait_sync(apr_device *d, KMTHANDLE sync, UINT64 value, DWORD ms)
{
    HANDLE ev = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!ev) return fail(d, "CreateEvent", (KNTSTATUS)0xC000009A);
    KWaitFromCpu w = { .device = d->device, .count = 1, .objects = &sync, .values = &value, .event = ev };
    KNTSTATUS st = kmt.WaitForSynchronizationObjectFromCpu(&w);
    int rc = APR_OK;
    if (!KNT_OK(st)) {
        rc = fail(d, "WaitForSynchronizationObjectFromCpu", st);
        CloseHandle(ev);
    } else if (WaitForSingleObject(ev, ms) != WAIT_OBJECT_0) {
        fail(d, "fence wait", KSTATUS_TIMEOUT);
        rc = APR_ERR_TIMEOUT;
        /* The kernel still holds a reference and may signal it later: closing our
         * handle is safe, the event object lives until the pending wait ends. */
        CloseHandle(ev);
    } else {
        CloseHandle(ev);
    }
    return rc;
}

static int find_luid(LUID *out)
{
    IDXGIFactory1 *f = NULL;
    int found = 0;
    /* DXGI is used for enumeration only. It creates no Direct3D device. */
    if (FAILED(CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&f))) return 0;
    for (UINT i = 0; !found; i++) {
        IDXGIAdapter1 *a = NULL;
        DXGI_ADAPTER_DESC1 desc;
        if (FAILED(IDXGIFactory1_EnumAdapters1(f, i, &a))) break;
        if (SUCCEEDED(IDXGIAdapter1_GetDesc1(a, &desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) &&
            desc.VendorId == 0x4d435242u && desc.DeviceId == 0x30323732u) {
            *out = desc.AdapterLuid;
            found = 1;
        }
        IDXGIAdapter1_Release(a);
    }
    IDXGIFactory1_Release(f);
    return found;
}

int apr_adapter_open(apr_device *d)
{
    memset(d, 0, sizeof(*d));
    if (!InitOnceExecuteOnce(&kmt_once, kmt_load, NULL, NULL)) return fail(d, "gdi32 entry points", (KNTSTATUS)0xC0000139);
    if (!find_luid(&d->luid)) { d->where = "DXGI enumeration"; return APR_ERR_NO_ADAPTER; }

    KOpenAdapterFromLuid oa = { d->luid, 0 };
    KNTSTATUS st = kmt.OpenAdapterFromLuid(&oa);
    if (!KNT_OK(st)) return fail(d, "OpenAdapterFromLuid", st);
    d->adapter = oa.adapter;

    KQueryAdapterInfo q = { d->adapter, KMTQAI_UMDRIVERPRIVATE, &d->info, sizeof(d->info) };
    st = kmt.QueryAdapterInfo(&q);
    if (!KNT_OK(st)) { fail(d, "QueryAdapterInfo", st); apr_device_close(d); return APR_ERR_KMT; }

    const vc7_adapter_info *n = &d->info;
    /* CORE0_IDENT0: "V3D" in the low bytes, major version on top. IDENT1[3:0]: minor. */
    if (n->magic != VC7_UMD_INFO_MAGIC || n->version != 1 || n->wddm_mode != 1 || n->abi_minor != 2 ||
        !(n->features & VC7_FEAT_ABI_V2_SEAMS) || !(n->features & VC7_FEAT_V3D_71_TBDR) ||
        n->user_va_limit != VC7_USER_GPU_VA_LIMIT ||
        (n->core0_ident[0] & 0xffffff) != 0x443356 || (n->core0_ident[0] >> 24) != 7 ||
        (n->core0_ident[1] & 0xf) != 1) {
        d->where = "vc7km ABI check";
        KCloseAdapter c = { d->adapter };
        kmt.CloseAdapter(&c);
        d->adapter = 0;             /* keep d->info for diagnostics */
        return APR_ERR_ABI;
    }
    return APR_OK;
}

int apr_device_open(apr_device *d)
{
    int rc = apr_adapter_open(d);
    if (rc) return rc;
    KNTSTATUS st;
    const char *where;

    KCreateDevice cd = { .adapter = d->adapter };
    where = "CreateDevice";
    if (!KNT_OK(st = kmt.CreateDevice(&cd))) goto bad;
    d->device = cd.device;

    KCreatePagingQueue pq = { .device = d->device };
    where = "CreatePagingQueue";
    if (!KNT_OK(st = kmt.CreatePagingQueue(&pq))) goto bad;
    d->paging = pq.queue;
    d->paging_sync = pq.sync;

    KCreateContextVirtual cc = { .device = d->device, .node = 0, .engine_affinity = 1 };
    where = "CreateContextVirtual";
    if (!KNT_OK(st = kmt.CreateContextVirtual(&cc))) goto bad;
    d->context = cc.context;

    KCreateSync2 cs = { .device = d->device, .info.type = KDDI_MONITORED_FENCE };
    where = "CreateSynchronizationObject2";
    if (!KNT_OK(st = kmt.CreateSynchronizationObject2(&cs))) goto bad;
    d->fence = cs.sync;
    d->fence_cpu = cs.info.monitored.cpu_va;

    rc = apr_bo_create(d, APR_CMD_SLOTS * APR_CMD_SLOT_BYTES, VC7_TIER_WRITE_COMBINED, &d->cmd);
    if (!rc) rc = apr_bo_map(d, &d->cmd);
    if (rc) { st = d->status; where = d->where; apr_device_close(d); d->status = st; d->where = where; }
    return rc;
bad:
    apr_device_close(d);
    return fail(d, where, st);
}

void apr_device_close(apr_device *d)
{
    if (d->device && d->fence && d->last_fence && !d->lost) apr_wait(d, d->last_fence, 5000);
    if (d->cmd.allocation) apr_bo_destroy(d, &d->cmd);
    if (d->fence)   { KDestroySync a = { d->fence };          kmt.DestroySynchronizationObject(&a); }
    if (d->context) { KDestroyContext a = { d->context };     kmt.DestroyContext(&a); }
    if (d->paging)  { KDestroyPagingQueue a = { d->paging };  kmt.DestroyPagingQueue(&a); }
    if (d->device)  { KDestroyDevice a = { d->device };       kmt.DestroyDevice(&a); }
    if (d->adapter) { KCloseAdapter a = { d->adapter };       kmt.CloseAdapter(&a); }
    d->fence_cpu = NULL;
    d->fence = d->context = d->paging = d->device = d->adapter = 0;
}

int apr_bo_create(apr_device *d, uint64_t size, uint32_t tier, apr_bo *out)
{
    memset(out, 0, sizeof(*out));
    if (!size || size > VC7_USER_GPU_VA_LIMIT - VC7_USER_GPU_VA_MIN || tier > VC7_TIER_CACHED_READBACK) return APR_ERR_ARG;
    size = (size + 4095) & ~4095ull;

    vc7_alloc_priv p = { .magic = VC7_ALLOC_PRIV_MAGIC, .version = 2, .tier = tier,
        .flags = tier == VC7_TIER_CACHED_READBACK ? VC7_ALLOC_FLAG_CPU_READBACK : 0,
        .size = size, .width = (uint32_t)size, .height = 1, .pitch = (uint32_t)size,
        .format = 21 /* D3DDDIFMT_A8R8G8B8 */, .mips = 1, .layers = 1 };
    KAllocationInfo2 ai = { .priv = &p, .priv_size = sizeof(p) };
    KCreateAllocation ca = { .device = d->device, .count = 1, .info = &ai };
    KNTSTATUS st = kmt.CreateAllocation2(&ca);
    if (!KNT_OK(st)) return fail(d, "CreateAllocation2", st);
    out->resource = ca.resource;
    out->allocation = ai.allocation;
    out->size = size;
    out->tier = tier;

    int rc;
    const char *where = "MakeResident";
    KMakeResident mr = { .queue = d->paging, .count = 1, .list = &out->allocation };
    st = kmt.MakeResident(&mr);
    if (!KNT_OK(st)) { rc = APR_ERR_KMT; goto bad; }
    if (st == KSTATUS_PENDING && (rc = wait_sync(d, d->paging_sync, mr.fence, 5000))) { st = d->status; goto bad; }

    where = "MapGpuVirtualAddress";
    KMapGpuVa m = { .queue = d->paging, .min = VC7_USER_GPU_VA_MIN, .max = VC7_USER_GPU_VA_LIMIT,
                    .allocation = out->allocation, .page_count = size / 4096, .protection = 1 /* write */ };
    st = kmt.MapGpuVirtualAddress(&m);
    if (!KNT_OK(st)) { rc = APR_ERR_KMT; goto bad; }
    if (st == KSTATUS_PENDING && (rc = wait_sync(d, d->paging_sync, m.fence, 5000))) { st = d->status; goto bad; }
    if (m.va < VC7_USER_GPU_VA_MIN || m.va + size > VC7_USER_GPU_VA_LIMIT) { rc = APR_ERR_ABI; goto bad; }
    out->va = (uint32_t)m.va;
    return APR_OK;
bad:
    apr_bo_destroy(d, out);
    d->where = where;
    d->status = st;
    return rc;
}

int apr_bo_map(apr_device *d, apr_bo *bo)
{
    if (bo->map) return APR_OK;
    KLock2 l = { .device = d->device, .allocation = bo->allocation };
    KNTSTATUS st = kmt.Lock2(&l);
    if (!KNT_OK(st) || !l.data) return fail(d, "Lock2", st);
    bo->map = l.data;
    return APR_OK;
}

void apr_bo_unmap(apr_device *d, apr_bo *bo)
{
    if (!bo->map) return;
    publish();
    KUnlock2 u = { d->device, bo->allocation };
    kmt.Unlock2(&u);
    bo->map = NULL;
}

/* vc7_escape.h, VC7_USER_CACHE_ESCAPE: the unprivileged operation on the caller's own
 * addresses that RasPutWin's D3D driver uses for its staging buffers. */
int apr_cache_sync(apr_device *d, void *p, uint64_t size)
{
    struct { uint32_t magic, version, op, flags; uint64_t va, bytes; } e =
        { 0x56433745u, 1, 12 /* UserCacheMaintain */, 0, (uintptr_t)p, size };
    _Static_assert(sizeof(e) == 32, "abi");
    KEscape k = { .adapter = d->adapter, .device = d->device, .priv = &e, .priv_size = sizeof(e), .context = d->context };
    KNTSTATUS st = kmt.Escape(&k);
    return KNT_OK(st) ? APR_OK : fail(d, "Escape(cache)", st);
}

/* The caller guarantees the GPU no longer uses the BO. VidMm also defers the free. */
void apr_bo_destroy(apr_device *d, apr_bo *bo)
{
    if (!bo->allocation) return;
    apr_bo_unmap(d, bo);
    KDestroyAllocation2 a = { .device = d->device, .resource = bo->resource };
    if (!bo->resource) { a.list = &bo->allocation; a.count = 1; }
    kmt.DestroyAllocation2(&a);
    memset(bo, 0, sizeof(*bo));
}

UINT64 apr_completed(const apr_device *d) { return d->fence_cpu ? *d->fence_cpu : 0; }

int apr_submit(apr_device *d, const vc7_cmd_packet *pkts, uint32_t count, UINT64 *fence)
{
    if (!count || count > VC7_CMD_MAX_PACKETS) return APR_ERR_ARG;
    if (d->lost) return APR_ERR_LOST;
    const unsigned slot = d->next_slot;
    if (d->slot_fence[slot]) {              /* never overwrite an in-flight stream */
        int rc = apr_wait(d, d->slot_fence[slot], 10000);
        if (rc) return rc;
    }
    uint8_t *dst = (uint8_t *)d->cmd.map + slot * APR_CMD_SLOT_BYTES;
    vc7_stream_header h = { VC7_CMD_STREAM_MAGIC, 1, count, (uint32_t)(sizeof(h) + count * sizeof(*pkts)) };
    memcpy(dst, &h, sizeof(h));
    memcpy(dst + sizeof(h), pkts, count * sizeof(*pkts));
    publish();

    KSubmitCommand sc = { .commands = d->cmd.va + slot * APR_CMD_SLOT_BYTES, .length = h.bytes,
                          .context_count = 1, .contexts = { d->context } };
    KNTSTATUS st = kmt.SubmitCommand(&sc);
    if (!KNT_OK(st)) { d->lost = 1; return fail(d, "SubmitCommand", st); }

    UINT64 value = d->last_fence + 1;
    KSignalFromGpu2 sg = { .count = 1, .objects = &d->fence, .context_count = 1,
                           .contexts = &d->context, .values = &value };
    st = kmt.SignalSynchronizationObjectFromGpu2(&sg);
    if (!KNT_OK(st)) { d->lost = 1; return fail(d, "SignalSynchronizationObjectFromGpu2", st); }
    d->last_fence = value;
    d->slot_fence[slot] = value;
    d->next_slot = (slot + 1) % APR_CMD_SLOTS;
    if (fence) *fence = value;
    return APR_OK;
}

int apr_wait(apr_device *d, UINT64 fence, DWORD timeout_ms)
{
    if (!fence) return APR_OK;
    if (fence > d->last_fence) return APR_ERR_ARG;
    int rc = wait_sync(d, d->fence, fence, timeout_ms);
    if (rc == APR_ERR_KMT) d->lost = 1;
    return rc;
}
