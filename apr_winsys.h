/* APR native winsys: V3D 7.1 through D3DKMT and the published vc7km ABI.
 * No Direct3D runtime, no private D3D UMD, no CPU rendering. */
#ifndef APR_WINSYS_H
#define APR_WINSYS_H
#include "d3dkmt_min.h"
#include "vc7_abi_min.h"

typedef struct {
    KMTHANDLE resource, allocation;
    uint32_t va;            /* 31-bit per-process V3D address */
    uint64_t size;
    uint32_t tier;
    void *map;              /* persistent CPU mapping or NULL */
} apr_bo;

enum { APR_CMD_SLOTS = 16, APR_CMD_SLOT_BYTES = 16384 };

typedef struct {
    KMTHANDLE adapter, device, paging, paging_sync, context, fence;
    LUID luid;
    vc7_adapter_info info;
    const volatile UINT64 *fence_cpu;       /* kernel-written completed value */
    UINT64 last_fence;                      /* last value queued for signal */
    UINT64 slot_fence[APR_CMD_SLOTS];
    unsigned next_slot;
    apr_bo cmd;
    KNTSTATUS status;                       /* last failing NTSTATUS */
    const char *where;                      /* call that failed */
    int lost;
} apr_device;

enum { APR_OK = 0, APR_ERR_NO_ADAPTER = -1, APR_ERR_ABI = -2, APR_ERR_KMT = -3,
       APR_ERR_TIMEOUT = -4, APR_ERR_ARG = -5, APR_ERR_LOST = -6 };

/* Finds the adapter dynamically and validates the ABI. Creates no GPU objects. */
int  apr_adapter_open(apr_device *d);
/* apr_adapter_open + device, paging queue, context, fence and command ring. */
int  apr_device_open(apr_device *d);
void apr_device_close(apr_device *d);

int  apr_bo_create(apr_device *d, uint64_t size, uint32_t tier, apr_bo *out);
int  apr_bo_map(apr_device *d, apr_bo *bo);
void apr_bo_unmap(apr_device *d, apr_bo *bo);
void apr_bo_destroy(apr_device *d, apr_bo *bo);

/* Cleans and invalidates the CPU cache for [p, p + size) of a cached-readback BO.
 * Call before the GPU first writes it, and before the CPU reads what the GPU wrote. */
int  apr_cache_sync(apr_device *d, void *p, uint64_t size);

/* Queues packets and a monitored fence signal. *fence receives the value. */
int  apr_submit(apr_device *d, const vc7_cmd_packet *pkts, uint32_t count, UINT64 *fence);
int  apr_wait(apr_device *d, UINT64 fence, DWORD timeout_ms);
UINT64 apr_completed(const apr_device *d);
#endif
