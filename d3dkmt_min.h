/* Minimal Win64 D3DKMT declarations for building without the WDK (Zig/MinGW).
 * Field layout cross-checked with Microsoft's public include/uapi/misc/d3dkmthk.h
 * (WSL2 kernel) and the WDDM 2.x documentation. Only what apr_winsys.c uses. */
#ifndef APR_D3DKMT_MIN_H
#define APR_D3DKMT_MIN_H

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stddef.h>
#include <stdint.h>

typedef LONG KNTSTATUS;
typedef UINT32 KMTHANDLE;
#define KNT_OK(s)        ((KNTSTATUS)(s) >= 0)
#define KSTATUS_PENDING  ((KNTSTATUS)0x00000103)
#define KSTATUS_TIMEOUT  ((KNTSTATUS)0x00000102)

enum { KMTQAI_UMDRIVERPRIVATE = 0 };
enum { KDDI_MONITORED_FENCE = 5 };

typedef struct { LUID luid; KMTHANDLE adapter; } KOpenAdapterFromLuid;
typedef struct { KMTHANDLE adapter; } KCloseAdapter;
typedef struct { KMTHANDLE adapter; UINT type; void *data; UINT size; } KQueryAdapterInfo;

typedef struct {
    union { KMTHANDLE adapter; void *pad; };
    UINT flags; KMTHANDLE device;
    void *command_buffer; UINT command_buffer_size;
    void *allocation_list; UINT allocation_list_size;
    void *patch_list; UINT patch_list_size;
} KCreateDevice;
typedef struct { KMTHANDLE device; } KDestroyDevice;

typedef struct {
    KMTHANDLE device; INT priority; KMTHANDLE queue, sync;
    void *fence_cpu_va; UINT physical_adapter;
} KCreatePagingQueue;
typedef struct { KMTHANDLE queue; } KDestroyPagingQueue;

typedef struct {
    KMTHANDLE device; UINT node, engine_affinity, flags;
    void *priv; UINT priv_size; UINT client_hint; KMTHANDLE context;
} KCreateContextVirtual;
typedef struct { KMTHANDLE context; } KDestroyContext;

typedef struct {
    UINT type, flags;
    union {
        struct { UINT64 initial; void *cpu_va; UINT64 gpu_va; UINT engine_affinity; } monitored;
        UINT64 reserved[8];
    };
    KMTHANDLE shared;
} KSyncInfo2;
typedef struct { KMTHANDLE device; KSyncInfo2 info; KMTHANDLE sync; } KCreateSync2;
typedef struct { KMTHANDLE sync; } KDestroySync;

typedef struct {
    KMTHANDLE allocation; const void *sysmem; void *priv; UINT priv_size;
    UINT vidpn_source; UINT flags; UINT64 gpu_va;
    union { UINT priority; UINT64 unused; }; UINT64 reserved[5];
} KAllocationInfo2;
typedef struct {
    KMTHANDLE device, resource, global_share;
    const void *rt_data; UINT rt_size;
    const void *priv; UINT priv_size;
    UINT count; KAllocationInfo2 *info; UINT flags; HANDLE rt_resource;
} KCreateAllocation;
typedef struct {
    KMTHANDLE device, resource; const KMTHANDLE *list; UINT count; UINT flags;
} KDestroyAllocation2;

typedef struct {
    KMTHANDLE queue; UINT count; const KMTHANDLE *list; const UINT *priorities;
    UINT flags; UINT64 fence; UINT64 bytes_to_trim;
} KMakeResident;
typedef struct {
    KMTHANDLE queue; UINT64 base, min, max; KMTHANDLE allocation;
    UINT64 page_offset, page_count, protection, driver_protection;
    UINT reserved0; UINT64 reserved1; UINT64 va; UINT64 fence;
} KMapGpuVa;

typedef struct { KMTHANDLE device, allocation; UINT flags; void *data; } KLock2;
typedef struct { KMTHANDLE device, allocation; } KUnlock2;

typedef struct {
    UINT64 commands; UINT length; UINT flags; UINT64 present_token;
    UINT context_count; KMTHANDLE contexts[64];
    void *priv; UINT priv_size;
    UINT num_primaries; KMTHANDLE primaries[16];
    UINT num_history; KMTHANDLE *history;
} KSubmitCommand;

typedef struct {
    UINT count; const KMTHANDLE *objects; UINT flags;
    UINT context_count; const KMTHANDLE *contexts;
    union { const UINT64 *values; UINT64 reserved[8]; };
} KSignalFromGpu2;
typedef struct {
    KMTHANDLE device; UINT count; const KMTHANDLE *objects; const UINT64 *values;
    HANDLE event; UINT flags;
} KWaitFromCpu;

typedef struct {
    KMTHANDLE adapter, device; UINT type, flags; void *priv; UINT priv_size; KMTHANDLE context;
} KEscape;                      /* type 0 = driver private */

_Static_assert(sizeof(KOpenAdapterFromLuid) == 12, "abi");
_Static_assert(sizeof(KEscape) == 32 && offsetof(KEscape, priv) == 16, "abi");
_Static_assert(sizeof(KQueryAdapterInfo) == 24, "abi");
_Static_assert(sizeof(KCreateDevice) == 64 && offsetof(KCreateDevice, device) == 12, "abi");
_Static_assert(sizeof(KCreatePagingQueue) == 32, "abi");
_Static_assert(sizeof(KCreateContextVirtual) == 40 && offsetof(KCreateContextVirtual, context) == 32, "abi");
_Static_assert(sizeof(KSyncInfo2) == 80, "abi");
_Static_assert(sizeof(KCreateSync2) == 96 && offsetof(KCreateSync2, sync) == 88, "abi");
_Static_assert(sizeof(KAllocationInfo2) == 96, "abi");
_Static_assert(sizeof(KCreateAllocation) == 72 && offsetof(KCreateAllocation, info) == 48, "abi");
_Static_assert(sizeof(KDestroyAllocation2) == 24, "abi");
_Static_assert(sizeof(KMakeResident) == 48, "abi");
_Static_assert(sizeof(KMapGpuVa) == 104 && offsetof(KMapGpuVa, va) == 88, "abi");
_Static_assert(sizeof(KLock2) == 24, "abi");
_Static_assert(offsetof(KSubmitCommand, contexts) == 28 && offsetof(KSubmitCommand, priv) == 288, "abi");
_Static_assert(sizeof(KSubmitCommand) == 384, "abi");
_Static_assert(sizeof(KSignalFromGpu2) == 96, "abi");
_Static_assert(sizeof(KWaitFromCpu) == 40, "abi");

#endif
