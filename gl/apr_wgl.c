/* OpenGL for Windows on VideoCore VII: Mesa's wgl frontend and v3d driver over apr_drm.c.
 * V3D copies each finished frame into a linear CPU-cached buffer and GDI shows it, like
 * wsi_apr_win32.c. No Direct3D. SPDX-License-Identifier: MIT */
#include <windows.h>
#include <stdio.h>

#include "pipe/p_context.h"
#include "pipe/p_screen.h"
#include "util/driconf.h"
#include "util/u_inlines.h"
#include "util/u_memory.h"
#include "util/xmlconfig.h"
#include "stw_device.h"
#include "stw_winsys.h"
#include "broadcom/common/v3d_limits.h"
#include "v3d_bufmgr.h"
#include "v3d_resource.h"
#include "v3d_screen.h"
#include "apr_posix.h"

int apr_cpu_cache_sync(void *p, uint64_t size);
void apr_stat_frame(void);

static const driOptionDescription v3d_options[] = {
#include "v3d/driinfo_v3d.h"
};

static struct pipe_screen *
create_screen(HDC dc)
{
   static driOptionCache info, cache;
   const int fd = open("apr:render", 0);
   if (fd < 0)
      return NULL;
   driParseOptionInfo(&info, v3d_options, ARRAY_SIZE(v3d_options));
   driParseConfigFiles(&cache, &info, &(driConfigFileParseParams) { .driverName = "v3d" });
   const struct pipe_screen_config config = { .options = &cache, .options_info = &info };
   return v3d_screen_create(fd, &config, NULL);
}

/* Each window has a few buffers. The program blits into a free one and goes on; the
 * presentation thread waits for the GPU and shows the buffers in order. */
enum { WINDOWS = 4, BUFFERS = 3 };
struct window {
   HWND wnd;
   struct pipe_screen *screen;
   struct pipe_resource *buffer[BUFFERS];
   bool busy[BUFFERS];
   unsigned last_use;
};
struct job {
   struct window *window;
   unsigned buffer;
   struct pipe_fence_handle *fence;
};
static struct window windows[WINDOWS];
static struct job queue[WINDOWS * BUFFERS];
static unsigned queue_head, queue_len, uses;
static SRWLOCK lock = SRWLOCK_INIT;
static CONDITION_VARIABLE queued = CONDITION_VARIABLE_INIT, shown = CONDITION_VARIABLE_INIT;
static bool has_thread;

static void
show(struct pipe_screen *screen, HWND wnd, struct pipe_resource *buf, struct pipe_fence_handle *fence)
{
   if (fence) {
      screen->fence_finish(screen, NULL, fence, OS_TIMEOUT_INFINITE);
      screen->fence_reference(screen, &fence, NULL);
   }
   struct v3d_resource *r = v3d_resource(buf);
   HDC dc = GetDC(wnd);
   if (!dc)
      return;      /* the window is gone */
   const uint8_t *p = (const uint8_t *)r->bo->map + r->slices[0].offset;
   const BITMAPINFO bmi = { .bmiHeader = { .biSize = sizeof(BITMAPINFOHEADER), .biWidth = r->slices[0].stride / 4,
      .biHeight = -(LONG)buf->height0, .biPlanes = 1, .biBitCount = 32, .biCompression = BI_RGB } };
   if (!apr_cpu_cache_sync(r->bo->map, r->bo->size))
      SetDIBitsToDevice(dc, 0, 0, buf->width0, buf->height0, 0, 0, 0, buf->height0, p, &bmi, DIB_RGB_COLORS);
   GdiFlush();
   ReleaseDC(wnd, dc);
}

static DWORD WINAPI
present_thread(void *arg)
{
   AcquireSRWLockExclusive(&lock);
   for (;;) {
      while (!queue_len)
         SleepConditionVariableSRW(&queued, &lock, INFINITE, 0);
      const struct job j = queue[queue_head];
      struct window *w = j.window;
      ReleaseSRWLockExclusive(&lock);
      show(w->screen, w->wnd, w->buffer[j.buffer], j.fence);
      AcquireSRWLockExclusive(&lock);
      queue_head = (queue_head + 1) % ARRAY_SIZE(queue);
      queue_len--;
      w->busy[j.buffer] = false;
      WakeAllConditionVariable(&shown);
   }
}

static void
drain(const struct window *w)
{
   for (unsigned i = 0; i < BUFFERS; i++)
      while (w->busy[i])
         SleepConditionVariableSRW(&shown, &lock, INFINITE, 0);
}

/* Called with the lock. */
static struct window *
get_window(struct pipe_screen *screen, HWND wnd, const struct pipe_resource *like)
{
   struct window *w = NULL;
   for (unsigned i = 0; i < WINDOWS; i++)
      if (windows[i].wnd == wnd)
         w = &windows[i];
   if (!w) {
      w = &windows[0];
      for (unsigned i = 1; i < WINDOWS; i++)
         if (windows[i].last_use < w->last_use)
            w = &windows[i];
   }
   w->last_use = ++uses;
   const struct pipe_resource *b = w->buffer[0];
   if (b && w->wnd == wnd && w->screen == screen && b->width0 == like->width0 && b->height0 == like->height0)
      return w;

   drain(w);
   for (unsigned i = 0; i < BUFFERS; i++)
      pipe_resource_reference(&w->buffer[i], NULL);
   w->wnd = wnd;
   w->screen = screen;
   const struct pipe_resource templ = {
      .target = PIPE_TEXTURE_2D, .format = PIPE_FORMAT_B8G8R8A8_UNORM,
      .width0 = like->width0, .height0 = like->height0, .depth0 = 1, .array_size = 1,
      .bind = PIPE_BIND_LINEAR | PIPE_BIND_RENDER_TARGET, .flags = PIPE_RESOURCE_FLAG_DRV_PRIV,
   };
   for (unsigned i = 0; i < BUFFERS; i++) {
      w->buffer[i] = screen->resource_create(screen, &templ);
      if (!w->buffer[i]) {
         while (i--)
            pipe_resource_reference(&w->buffer[i], NULL);
         return NULL;
      }
      /* Maps it for good. No dirty line may be written back over the first frame. */
      struct v3d_resource *r = v3d_resource(w->buffer[i]);
      apr_cpu_cache_sync(v3d_bo_map(r->bo), r->bo->size);
   }
   return w;
}

static void
present(struct pipe_screen *screen, struct pipe_context *ctx, struct pipe_resource *res, HDC dc)
{
   HWND wnd = WindowFromDC(dc);
   if (!ctx || !res || !wnd)
      return;
   AcquireSRWLockExclusive(&lock);
   if (!has_thread) {
      HMODULE self;      /* the thread never ends, so the library must stay */
      GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)present_thread, &self);
      HANDLE t = CreateThread(NULL, 0, present_thread, NULL, 0, NULL);
      has_thread = t != NULL;
      if (t)
         CloseHandle(t);
   }
   struct window *w = get_window(screen, wnd, res);
   unsigned i = 0;
   while (w) {
      for (i = 0; i < BUFFERS && w->busy[i]; i++)
         ;
      if (i < BUFFERS)
         break;
      SleepConditionVariableSRW(&shown, &lock, INFINITE, 0);
   }
   if (w)
      w->busy[i] = true;
   ReleaseSRWLockExclusive(&lock);
   if (!w)
      return;

   const struct pipe_blit_info blit = {
      .src = { .resource = res, .format = util_format_linear(res->format), .box = { .width = res->width0, .height = res->height0, .depth = 1 } },
      .dst = { .resource = w->buffer[i], .format = w->buffer[i]->format, .box = { .width = res->width0, .height = res->height0, .depth = 1 } },
      .mask = PIPE_MASK_RGBA, .filter = PIPE_TEX_FILTER_NEAREST,
   };
   struct pipe_fence_handle *fence = NULL;
   ctx->blit(ctx, &blit);
   ctx->flush(ctx, &fence, 0);
   apr_stat_frame();

   AcquireSRWLockExclusive(&lock);
   if (has_thread) {
      queue[(queue_head + queue_len++) % ARRAY_SIZE(queue)] = (struct job) { w, i, fence };
      WakeConditionVariable(&queued);
   } else {
      show(screen, wnd, w->buffer[i], fence);
      w->busy[i] = false;
   }
   ReleaseSRWLockExclusive(&lock);
}

static struct stw_winsys_framebuffer *
create_framebuffer(struct pipe_screen *screen, HWND wnd, int format)
{
   return NULL;
}

static const char *
get_name(void)
{
   return "v3d";
}

static const struct stw_winsys winsys = {
   .create_screen = create_screen,
   .present = present,
   .create_framebuffer = create_framebuffer,
   .get_name = get_name,
};

BOOL WINAPI
DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
   switch (reason) {
   case DLL_PROCESS_ATTACH:
      stw_init(&winsys);
      stw_init_thread();
      break;
   case DLL_THREAD_ATTACH:
      stw_init_thread();
      break;
   case DLL_THREAD_DETACH:
      stw_cleanup_thread();
      break;
   case DLL_PROCESS_DETACH:
      if (!reserved) {
         stw_cleanup_thread();
         stw_cleanup();
      } else {
         stw_dev = NULL;      /* the process is ending, threads are gone */
      }
      break;
   }
   return TRUE;
}