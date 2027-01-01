/* KMS is absent on Windows; these only let Mesa compile. SPDX-License-Identifier: MIT */
#ifndef APR_XF86DRMMODE_H
#define APR_XF86DRMMODE_H
#include "xf86drm.h"
typedef enum { DRM_MODE_CONNECTED = 1, DRM_MODE_DISCONNECTED = 2, DRM_MODE_UNKNOWNCONNECTION = 3 } drmModeConnection;
typedef struct { int count_connectors; uint32_t *connectors; } drmModeRes, *drmModeResPtr;
typedef struct { drmModeConnection connection; } drmModeConnector, *drmModeConnectorPtr;
static inline drmModeResPtr drmModeGetResources(int fd) { (void)fd; return NULL; }
static inline drmModeConnectorPtr drmModeGetConnector(int fd, uint32_t id) { (void)fd; (void)id; return NULL; }
static inline void drmModeFreeConnector(drmModeConnectorPtr c) { (void)c; }
static inline void drmModeFreeResources(drmModeResPtr r) { (void)r; }
#endif
