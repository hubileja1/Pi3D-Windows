/* Win32 swapchain for the APR V3DV port. V3D renders and copies each frame into
 * a linear host-visible buffer; GDI puts that buffer into the window. Neither
 * Direct3D nor DXGI is involved. Structure follows Mesa's wsi_common_win32.cpp.
 * SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "util/timespec.h"
#include "util/os_time.h"
#include "util/cnd_monotonic.h"
#include "vk_format.h"
#include "vk_instance.h"
#include "vk_physical_device.h"
#include "vk_util.h"
#include "wsi_common_entrypoints.h"
#include "wsi_common_private.h"
#include "apr_taskbar.h"

/* apr_drm.c. The presentation buffer is CPU-cached and the GPU does not snoop. */
int apr_cpu_cache_sync(void *p, uint64_t size);
void apr_stat_frame(void);

/* Read by wsi_common.c while it configures a swapchain. */
__thread bool apr_linear_swapchain;

struct apr_wsi { struct wsi_interface base; };

struct apr_image {
   struct wsi_image base;
   bool busy;
};

struct apr_chain {
   struct wsi_swapchain base;
   mtx_t mutex;
   struct u_cnd_monotonic idle;
   VkResult status;
   HWND wnd;
   VkExtent2D extent;
   HRESULT (WINAPI *dwm_flush)(void);
   /* Presentation thread: shows queued images in order. */
   thrd_t thread;
   bool has_thread, quit;
   struct u_cnd_monotonic work;
   uint32_t *queue, queue_head, queue_len;   /* ring of image_count entries */
   ULONGLONG whole;                          /* when all of the window was last drawn */
   bool skipped;                             /* the last image lacks the part under the taskbar */
   int64_t t_sync, t_gdi, t_flush;           /* ns, logged with APR_DEBUG */
   unsigned shown;
   struct apr_image images[0];
};

VKAPI_ATTR VkBool32 VKAPI_CALL
wsi_GetPhysicalDeviceWin32PresentationSupportKHR(VkPhysicalDevice physicalDevice, uint32_t queueFamilyIndex)
{
   VK_FROM_HANDLE(vk_physical_device, pdevice, physicalDevice);
   return (pdevice->wsi_device->queue_supports_blit & BITFIELD64_BIT(queueFamilyIndex)) != 0;
}

VKAPI_ATTR VkResult VKAPI_CALL
wsi_CreateWin32SurfaceKHR(VkInstance _instance, const VkWin32SurfaceCreateInfoKHR *info,
                          const VkAllocationCallbacks *alloc, VkSurfaceKHR *out)
{
   VK_FROM_HANDLE(vk_instance, instance, _instance);
   VkIcdSurfaceWin32 *s = vk_zalloc2(&instance->alloc, alloc, sizeof(*s), 8, VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);
   if (!s)
      return VK_ERROR_OUT_OF_HOST_MEMORY;
   s->base.platform = VK_ICD_WSI_PLATFORM_WIN32;
   s->hinstance = info->hinstance;
   s->hwnd = info->hwnd;
   *out = VkIcdSurfaceBase_to_handle(&s->base);
   return VK_SUCCESS;
}

void
wsi_win32_surface_destroy(VkIcdSurfaceBase *surface, VkInstance _instance, const VkAllocationCallbacks *alloc)
{
   VK_FROM_HANDLE(vk_instance, instance, _instance);
   vk_free2(&instance->alloc, alloc, surface);
}

static VkResult
get_support(VkIcdSurfaceBase *surface, struct wsi_device *wsi, uint32_t family, VkBool32 *supported)
{
   *supported = (wsi->queue_supports_blit & BITFIELD64_BIT(family)) != 0;
   return VK_SUCCESS;
}

static VkResult
get_capabilities2(VkIcdSurfaceBase *surface, struct wsi_device *wsi, const void *info_next,
                  VkSurfaceCapabilities2KHR *caps)
{
   RECT r;
   if (!GetClientRect(((VkIcdSurfaceWin32 *)surface)->hwnd, &r))
      return VK_ERROR_SURFACE_LOST_KHR;

   VkSurfaceCapabilitiesKHR *c = &caps->surfaceCapabilities;
   c->minImageCount = 2;
   c->maxImageCount = 0;
   c->currentExtent = (VkExtent2D) { r.right - r.left, r.bottom - r.top };
   c->minImageExtent = (VkExtent2D) { 1, 1 };
   c->maxImageExtent = (VkExtent2D) { wsi->maxImageDimension2D, wsi->maxImageDimension2D };
   c->supportedTransforms = c->currentTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
   c->maxImageArrayLayers = 1;
   c->supportedCompositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;

   VkImageUsageFlags usage = wsi_caps_get_image_usage();
   VK_FROM_HANDLE(vk_physical_device, pdevice, wsi->pdevice);
   if (pdevice->supported_extensions.EXT_attachment_feedback_loop_layout)
      usage |= VK_IMAGE_USAGE_ATTACHMENT_FEEDBACK_LOOP_BIT_EXT;
   VkImageUsageFlags2CreateInfoKHR *usage2 = vk_find_struct(caps->pNext, IMAGE_USAGE_FLAGS_2_CREATE_INFO_KHR);
   if (usage2)
      usage2->usage = usage;
   else
      c->supportedUsageFlags = usage;

   const VkSurfacePresentModeKHR *mode = vk_find_struct_const(info_next, SURFACE_PRESENT_MODE_KHR);
   vk_foreach_struct(sType, ext, caps->pNext) {
      switch (sType) {
      case VK_STRUCTURE_TYPE_SURFACE_PROTECTED_CAPABILITIES_KHR:
         ((VkSurfaceProtectedCapabilitiesKHR *)ext)->supportsProtected = VK_FALSE;
         break;
      case VK_STRUCTURE_TYPE_SURFACE_PRESENT_SCALING_CAPABILITIES_KHR: {
         VkSurfacePresentScalingCapabilitiesKHR *s = (void *)ext;
         s->supportedPresentScaling = 0;
         s->supportedPresentGravityX = 0;
         s->supportedPresentGravityY = 0;
         s->minScaledImageExtent = c->minImageExtent;
         s->maxScaledImageExtent = c->maxImageExtent;
         break;
      }
      case VK_STRUCTURE_TYPE_SURFACE_PRESENT_MODE_COMPATIBILITY_KHR: {
         VkSurfacePresentModeCompatibilityKHR *m = (void *)ext;
         if (!m->pPresentModes) {
            m->presentModeCount = 1;
         } else if (m->presentModeCount && mode) {
            m->pPresentModes[0] = mode->presentMode;
            m->presentModeCount = 1;
         }
         break;
      }
      case VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_PRESENT_ID_2_KHR:
         ((VkSurfaceCapabilitiesPresentId2KHR *)ext)->presentId2Supported = VK_TRUE;
         break;
      case VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_PRESENT_WAIT_2_KHR:
         ((VkSurfaceCapabilitiesPresentWait2KHR *)ext)->presentWait2Supported = VK_TRUE;
         break;
      default:
         break;
      }
   }
   return VK_SUCCESS;
}

/* GDI bitmaps are BGRX, so only BGRA formats can be shown without conversion. */
static const VkFormat formats[] = { VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_B8G8R8A8_SRGB };

static VkResult
get_formats(VkIcdSurfaceBase *surface, struct wsi_device *wsi, uint32_t *count, VkSurfaceFormatKHR *list)
{
   VK_OUTARRAY_MAKE_TYPED(VkSurfaceFormatKHR, out, list, count);
   for (unsigned i = 0; i < ARRAY_SIZE(formats); i++) {
      vk_outarray_append_typed(VkSurfaceFormatKHR, &out, f) {
         f->format = formats[i];
         f->colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
      }
   }
   return vk_outarray_status(&out);
}

static VkResult
get_formats2(VkIcdSurfaceBase *surface, struct wsi_device *wsi, const void *info_next, uint32_t *count,
             VkSurfaceFormat2KHR *list)
{
   VK_OUTARRAY_MAKE_TYPED(VkSurfaceFormat2KHR, out, list, count);
   for (unsigned i = 0; i < ARRAY_SIZE(formats); i++) {
      vk_outarray_append_typed(VkSurfaceFormat2KHR, &out, f) {
         f->surfaceFormat.format = formats[i];
         f->surfaceFormat.colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
      }
   }
   return vk_outarray_status(&out);
}

static VkResult
get_present_modes(VkIcdSurfaceBase *surface, struct wsi_device *wsi, uint32_t *count, VkPresentModeKHR *list)
{
   VK_OUTARRAY_MAKE_TYPED(VkPresentModeKHR, out, list, count);
   vk_outarray_append_typed(VkPresentModeKHR, &out, m) *m = VK_PRESENT_MODE_FIFO_KHR;
   vk_outarray_append_typed(VkPresentModeKHR, &out, m) *m = VK_PRESENT_MODE_IMMEDIATE_KHR;
   return vk_outarray_status(&out);
}

static VkResult
get_present_rectangles(VkIcdSurfaceBase *surface, struct wsi_device *wsi, uint32_t *count, VkRect2D *list)
{
   VK_OUTARRAY_MAKE_TYPED(VkRect2D, out, list, count);
   vk_outarray_append_typed(VkRect2D, &out, r)
      *r = (VkRect2D) { .extent = { UINT32_MAX, UINT32_MAX } };
   return vk_outarray_status(&out);
}

static struct wsi_image *
get_wsi_image(struct wsi_swapchain *base, uint32_t i)
{
   return &((struct apr_chain *)base)->images[i].base;
}

static VkResult
release_images(struct wsi_swapchain *base, uint32_t count, const uint32_t *indices)
{
   struct apr_chain *chain = (struct apr_chain *)base;
   mtx_lock(&chain->mutex);
   for (uint32_t i = 0; i < count; i++)
      chain->images[indices[i]].busy = false;
   u_cnd_monotonic_broadcast(&chain->idle);
   mtx_unlock(&chain->mutex);
   return VK_SUCCESS;
}

static VkResult
acquire_next_image(struct wsi_swapchain *base, const VkAcquireNextImageInfoKHR *info, uint32_t *index)
{
   struct apr_chain *chain = (struct apr_chain *)base;
   struct timespec deadline;
   timespec_from_nsec(&deadline, os_time_get_absolute_timeout(info->timeout));

   mtx_lock(&chain->mutex);
   VkResult result = chain->status;
   while (result == VK_SUCCESS) {
      uint32_t i = 0;
      while (i < chain->base.image_count && chain->images[i].busy)
         i++;
      if (i < chain->base.image_count) {
         chain->images[i].busy = true;
         *index = i;
         break;
      }
      if (info->timeout == 0)
         result = VK_NOT_READY;
      else if (u_cnd_monotonic_timedwait(&chain->idle, &chain->mutex, &deadline) == thrd_timedout)
         result = VK_TIMEOUT;
   }
   mtx_unlock(&chain->mutex);

   RECT r;
   if (result == VK_SUCCESS && GetClientRect(chain->wnd, &r) &&
       (r.right != (LONG)chain->extent.width || r.bottom != (LONG)chain->extent.height))
      return VK_SUBOPTIMAL_KHR;
   return result;
}

/* Runs on the presentation thread, without the mutex. */
static VkResult
show_image(struct apr_chain *chain, HDC dc, uint32_t index, bool whole)
{
   struct apr_image *image = &chain->images[index];
   RECT r;
   const BITMAPINFO bmi = { .bmiHeader = {
      .biSize = sizeof(BITMAPINFOHEADER),
      .biWidth = image->base.row_pitches[0] / 4,
      .biHeight = -(LONG)chain->extent.height,
      .biPlanes = 1,
      .biBitCount = 32,
      .biCompression = BI_RGB,
   } };
   /* The image may be reused once this returns, so always wait for the GPU first. */
   if (chain->base.wsi->WaitForFences(chain->base.device, 1, &chain->base.fences[index], true, ~0ull) != VK_SUCCESS)
      return VK_ERROR_DEVICE_LOST;
   if (!dc || !GetClientRect(chain->wnd, &r))
      return VK_ERROR_SURFACE_LOST_KHR;

   VkResult result = VK_SUCCESS;
   const int64_t t0 = os_time_get_nano();
   int64_t t1 = t0, t2 = t0;
   if (r.right > 0 && r.bottom > 0) {   /* nothing to show while minimized */
      if (apr_cpu_cache_sync(image->base.cpu_map, image->base.sizes[0]))
         return VK_ERROR_DEVICE_LOST;
      t1 = os_time_get_nano();
      const ULONGLONG now = GetTickCount64();
      whole |= now - chain->whole >= APR_WHOLE_MS;
      chain->skipped = !whole && apr_skip_taskbar(chain->wnd, dc);
      if (whole)
         chain->whole = now;
      const int lines = SetDIBitsToDevice(dc, 0, 0, chain->extent.width, chain->extent.height, 0, 0, 0,
                             chain->extent.height, image->base.cpu_map, &bmi, DIB_RGB_COLORS);
      SelectClipRgn(dc, NULL);
      if (!lines)
         return VK_ERROR_SURFACE_LOST_KHR;
      GdiFlush();
      t2 = os_time_get_nano();
      if (r.right != (LONG)chain->extent.width || r.bottom != (LONG)chain->extent.height)
         result = VK_SUBOPTIMAL_KHR;
   }
   if (chain->base.present_mode == VK_PRESENT_MODE_FIFO_KHR && chain->dwm_flush)
      chain->dwm_flush();                     /* one frame per desktop composition */
   chain->t_sync += t1 - t0;
   chain->t_gdi += t2 - t1;
   chain->t_flush += os_time_get_nano() - t2;
   chain->shown++;
   return result;
}

static int
present_thread(void *arg)
{
   struct apr_chain *chain = arg;
   HDC dc = GetDC(chain->wnd);                /* must be released by the same thread */
   uint32_t last = 0;
   mtx_lock(&chain->mutex);
   for (;;) {
      while (!chain->queue_len && !chain->quit) {
         if (!chain->skipped) {
            u_cnd_monotonic_wait(&chain->work, &chain->mutex);
            continue;
         }
         struct timespec deadline;
         timespec_from_nsec(&deadline, os_time_get_absolute_timeout(APR_IDLE_MS * 1000000ull));
         if (u_cnd_monotonic_timedwait(&chain->work, &chain->mutex, &deadline) != thrd_timedout ||
             chain->queue_len || chain->quit)
            continue;
         /* No new frame: complete the last one, unless the program already draws into it. */
         chain->skipped = false;
         if (chain->images[last].busy)
            continue;
         chain->images[last].busy = true;
         mtx_unlock(&chain->mutex);
         show_image(chain, dc, last, true);
         mtx_lock(&chain->mutex);
         chain->images[last].busy = false;
         u_cnd_monotonic_broadcast(&chain->idle);
      }
      if (!chain->queue_len)
         break;                               /* everything queued has been shown */
      const uint32_t index = chain->queue[chain->queue_head];
      mtx_unlock(&chain->mutex);
      const VkResult result = show_image(chain, dc, index, false);
      last = index;
      mtx_lock(&chain->mutex);
      if (result < 0)
         chain->status = result;
      chain->queue_head = (chain->queue_head + 1) % chain->base.image_count;
      chain->queue_len--;
      chain->images[index].busy = false;
      u_cnd_monotonic_broadcast(&chain->idle);
   }
   mtx_unlock(&chain->mutex);
   if (dc)
      ReleaseDC(chain->wnd, dc);
   return 0;
}

/* The GPU may still be working on the image. */
static VkResult
queue_present(struct wsi_swapchain *base, uint32_t index, uint64_t present_id, const VkPresentRegionKHR *damage)
{
   struct apr_chain *chain = (struct apr_chain *)base;
   RECT r;

   apr_stat_frame();
   mtx_lock(&chain->mutex);
   VkResult result = chain->status;
   assert(chain->queue_len < chain->base.image_count);
   chain->queue[(chain->queue_head + chain->queue_len++) % chain->base.image_count] = index;
   u_cnd_monotonic_signal(&chain->work);
   mtx_unlock(&chain->mutex);

   if (result == VK_SUCCESS && GetClientRect(chain->wnd, &r) &&
       (r.right != (LONG)chain->extent.width || r.bottom != (LONG)chain->extent.height))
      return VK_SUBOPTIMAL_KHR;
   return result;
}

static VkResult
wait_for_present(struct wsi_swapchain *base, uint64_t id, uint64_t timeout)
{
   return wsi_swapchain_wait_for_present_semaphore(base, id, timeout);
}

static VkResult
destroy_chain(struct wsi_swapchain *base, const VkAllocationCallbacks *alloc)
{
   struct apr_chain *chain = (struct apr_chain *)base;
   if (chain->has_thread) {
      mtx_lock(&chain->mutex);
      chain->quit = true;
      u_cnd_monotonic_signal(&chain->work);
      mtx_unlock(&chain->mutex);
      thrd_join(chain->thread, NULL);
      if (chain->shown && getenv("APR_DEBUG"))
         fprintf(stderr, "apr: %u frames shown, cache %.2f ms, GDI %.2f ms, DWM wait %.2f ms\n", chain->shown,
                 chain->t_sync / 1e6 / chain->shown, chain->t_gdi / 1e6 / chain->shown, chain->t_flush / 1e6 / chain->shown);
   }
   for (uint32_t i = 0; i < chain->base.image_count; i++)
      wsi_destroy_image(&chain->base, &chain->images[i].base);
   wsi_swapchain_finish(&chain->base);
   u_cnd_monotonic_destroy(&chain->work);
   u_cnd_monotonic_destroy(&chain->idle);
   mtx_destroy(&chain->mutex);
   vk_free(alloc, chain);
   return VK_SUCCESS;
}

static VkResult
create_swapchain(VkIcdSurfaceBase *surface, VkDevice device, struct wsi_device *wsi,
                 const VkSwapchainCreateInfoKHR *info, const VkAllocationCallbacks *alloc,
                 struct wsi_swapchain **out)
{
   const uint32_t count = MAX2(info->minImageCount, 2);
   struct apr_chain *chain = vk_zalloc(alloc, sizeof(*chain) + count * (sizeof(chain->images[0]) + sizeof(uint32_t)), 8,
                                       VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);
   if (!chain)
      return VK_ERROR_OUT_OF_HOST_MEMORY;
   if (mtx_init(&chain->mutex, mtx_plain) != thrd_success) {
      vk_free(alloc, chain);
      return VK_ERROR_OUT_OF_HOST_MEMORY;
   }
   if (u_cnd_monotonic_init(&chain->idle) != thrd_success) {
      mtx_destroy(&chain->mutex);
      vk_free(alloc, chain);
      return VK_ERROR_OUT_OF_HOST_MEMORY;
   }

   if (u_cnd_monotonic_init(&chain->work) != thrd_success) {
      u_cnd_monotonic_destroy(&chain->idle);
      mtx_destroy(&chain->mutex);
      vk_free(alloc, chain);
      return VK_ERROR_OUT_OF_HOST_MEMORY;
   }
   chain->queue = (uint32_t *)&chain->images[count];

   const struct wsi_cpu_image_params params = { .base.image_type = WSI_IMAGE_TYPE_CPU };
   /* V3D can draw and copy to linear images, but not sample or load texels from them. */
   apr_linear_swapchain = !(info->imageUsage & ~(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT));
   VkResult result = wsi_swapchain_init(wsi, &chain->base, device, info, &params.base, alloc);
   apr_linear_swapchain = false;
   if (result != VK_SUCCESS) {
      u_cnd_monotonic_destroy(&chain->work);
      u_cnd_monotonic_destroy(&chain->idle);
      mtx_destroy(&chain->mutex);
      vk_free(alloc, chain);
      return result;
   }
   chain->base.destroy = destroy_chain;
   chain->base.get_wsi_image = get_wsi_image;
   chain->base.acquire_next_image = acquire_next_image;
   chain->base.release_images = release_images;
   chain->base.queue_present = queue_present;
   chain->base.wait_for_present = wait_for_present;
   chain->base.wait_for_present2 = wait_for_present;
   chain->base.present_mode = wsi_swapchain_get_present_mode(wsi, info);
   chain->extent = info->imageExtent;
   chain->wnd = ((VkIcdSurfaceWin32 *)surface)->hwnd;
   HMODULE dwm = LoadLibraryExW(L"dwmapi.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
   if (dwm)
      chain->dwm_flush = (HRESULT (WINAPI *)(void))(void *)GetProcAddress(dwm, "DwmFlush");

   for (uint32_t i = 0; i < count && result == VK_SUCCESS; i++) {
      result = wsi_create_image(&chain->base, &chain->base.image_info, &chain->images[i].base);
      if (result == VK_SUCCESS) {
         chain->base.image_count++;
         /* No dirty line may be written back over the first frame. */
         if (apr_cpu_cache_sync(chain->images[i].base.cpu_map, chain->images[i].base.sizes[0]))
            result = VK_ERROR_OUT_OF_DEVICE_MEMORY;
      }
   }
   if (result == VK_SUCCESS) {
      chain->has_thread = thrd_create(&chain->thread, present_thread, chain) == thrd_success;
      if (!chain->has_thread)
         result = VK_ERROR_OUT_OF_HOST_MEMORY;
   }
   if (result != VK_SUCCESS) {
      destroy_chain(&chain->base, alloc);
      return result;
   }
   *out = &chain->base;
   return VK_SUCCESS;
}

/* There is one V3D device, and DRM presentation is not built. */
bool
wsi_common_drm_devices_equal(int fd_a, int fd_b)
{
   return true;
}

/* wsi_common.c refers to these; this port never creates DXGI images. */
enum wsi_swapchain_blit_type
wsi_dxgi_image_needs_blit(const struct wsi_device *wsi, const struct wsi_dxgi_image_params *params, VkDevice device)
{
   UNREACHABLE("DXGI images are not used");
}

VkResult
wsi_dxgi_configure_image(const struct wsi_swapchain *chain, const VkSwapchainCreateInfoKHR *info,
                         const struct wsi_dxgi_image_params *params, struct wsi_image_info *out)
{
   return VK_ERROR_FEATURE_NOT_PRESENT;
}

VkResult
wsi_win32_init_wsi(struct wsi_device *wsi_device, const VkAllocationCallbacks *alloc, VkPhysicalDevice pdevice)
{
   struct apr_wsi *wsi = vk_zalloc(alloc, sizeof(*wsi), 8, VK_SYSTEM_ALLOCATION_SCOPE_INSTANCE);
   wsi_device->wsi[VK_ICD_WSI_PLATFORM_WIN32] = wsi ? &wsi->base : NULL;
   if (!wsi)
      return VK_ERROR_OUT_OF_HOST_MEMORY;
   wsi->base.get_support = get_support;
   wsi->base.get_capabilities2 = get_capabilities2;
   wsi->base.get_formats = get_formats;
   wsi->base.get_formats2 = get_formats2;
   wsi->base.get_present_modes = get_present_modes;
   wsi->base.get_present_rectangles = get_present_rectangles;
   wsi->base.create_swapchain = create_swapchain;
   return VK_SUCCESS;
}

void
wsi_win32_finish_wsi(struct wsi_device *wsi_device, const VkAllocationCallbacks *alloc)
{
   if (wsi_device->wsi[VK_ICD_WSI_PLATFORM_WIN32])
      vk_free(alloc, wsi_device->wsi[VK_ICD_WSI_PLATFORM_WIN32]);
}