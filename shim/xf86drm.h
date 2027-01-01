/* Windows stand-in for the part of libdrm that Mesa V3DV calls.
 * Implemented by apr_drm.c on top of D3DKMT. SPDX-License-Identifier: MIT */
#ifndef APR_XF86DRM_H
#define APR_XF86DRM_H
#include <stdint.h>
#include <stddef.h>
#include <sys/types.h>
#include "drm-uapi/drm.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct _drmVersion {
   int version_major, version_minor, version_patchlevel;
   int name_len;  char *name;
   int date_len;  char *date;
   int desc_len;  char *desc;
} drmVersion, *drmVersionPtr;

enum { DRM_NODE_PRIMARY = 0, DRM_NODE_CONTROL = 1, DRM_NODE_RENDER = 2, DRM_NODE_MAX = 3 };
enum { DRM_BUS_PCI = 0, DRM_BUS_USB = 1, DRM_BUS_PLATFORM = 2, DRM_BUS_HOST1X = 3 };

typedef struct { uint16_t domain; uint8_t bus, dev, func; } drmPciBusInfo;
typedef struct { uint16_t vendor_id, device_id, subvendor_id, subdevice_id; uint8_t revision_id; } drmPciDeviceInfo;

typedef struct _drmDevice {
   char **nodes;
   int available_nodes;
   int bustype;
   union { drmPciBusInfo *pci; } businfo;
   union { drmPciDeviceInfo *pci; } deviceinfo;
} drmDevice, *drmDevicePtr;

int drmIoctl(int fd, unsigned long request, void *arg);
drmVersionPtr drmGetVersion(int fd);
void drmFreeVersion(drmVersionPtr v);
int drmGetDevices2(uint32_t flags, drmDevicePtr devices[], int max);
void drmFreeDevices(drmDevicePtr devices[], int count);
int drmGetDevice2(int fd, uint32_t flags, drmDevicePtr *device);
void drmFreeDevice(drmDevicePtr *device);
int drmDevicesEqual(drmDevicePtr a, drmDevicePtr b);
int drmIsKMS(int fd);
int drmGetCap(int fd, uint64_t capability, uint64_t *value);
int drmPrimeHandleToFD(int fd, uint32_t handle, uint32_t flags, int *prime_fd);
int drmPrimeFDToHandle(int fd, int prime_fd, uint32_t *handle);
int drmCloseBufferHandle(int fd, uint32_t handle);

int drmSyncobjCreate(int fd, uint32_t flags, uint32_t *handle);
int drmSyncobjDestroy(int fd, uint32_t handle);
int drmSyncobjHandleToFD(int fd, uint32_t handle, int *obj_fd);
int drmSyncobjFDToHandle(int fd, int obj_fd, uint32_t *handle);
int drmSyncobjImportSyncFile(int fd, uint32_t handle, int sync_file_fd);
int drmSyncobjExportSyncFile(int fd, uint32_t handle, int *sync_file_fd);
int drmSyncobjWait(int fd, uint32_t *handles, unsigned num_handles, int64_t timeout_nsec,
                   unsigned flags, uint32_t *first_signaled);
int drmSyncobjReset(int fd, const uint32_t *handles, uint32_t count);
int drmSyncobjSignal(int fd, const uint32_t *handles, uint32_t count);
int drmSyncobjTimelineSignal(int fd, const uint32_t *handles, uint64_t *points, uint32_t count);
int drmSyncobjTimelineWait(int fd, uint32_t *handles, uint64_t *points, unsigned num_handles,
                           int64_t timeout_nsec, unsigned flags, uint32_t *first_signaled);
int drmSyncobjQuery2(int fd, uint32_t *handles, uint64_t *points, uint32_t count, uint32_t flags);
int drmSyncobjTransfer(int fd, uint32_t dst, uint64_t dst_point, uint32_t src, uint64_t src_point, uint32_t flags);

#ifdef __cplusplus
}
#endif
#endif
