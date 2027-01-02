/* Leaves the part of a window that lies under the taskbar out of each new frame.
 *
 * The taskbar is translucent, so Windows redraws it with every frame that changes something below
 * it. On VideoCore VII that took a third of the GPU: a 1920x1080 window on a 1920x1080 screen ran
 * at 29 fps, one that ended above the taskbar at 50. The hidden part keeps an older frame, and so does
 * one pixel around it: a change that touches the taskbar's edge costs as much as one below it.
 * SPDX-License-Identifier: MIT */
#ifndef APR_TASKBAR_H
#define APR_TASKBAR_H
#include <stdbool.h>
#include <windows.h>

/* The whole window is drawn twice a second, and once more when no new frame has come for a while. */
enum { APR_WHOLE_MS = 500, APR_IDLE_MS = 250 };

/* Restricts drawing on dc, a DC of wnd with no clip region. Undo it with SelectClipRgn(dc, NULL).
 * Returns whether anything is left out. */
static inline bool
apr_skip_taskbar(HWND wnd, HDC dc)
{
   static const WCHAR *const classes[] = { L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd" };
   RECT client;
   POINT origin = { 0, 0 };
   if (!GetClientRect(wnd, &client) || !ClientToScreen(wnd, &origin))
      return false;
   bool skipped = false;
   OffsetRect(&client, origin.x, origin.y);
   for (int k = 0; k < 2; k++) {
      HWND bar = NULL;
      while ((bar = FindWindowExW(NULL, bar, classes[k], NULL))) {
         RECT r, both;
         if (!IsWindowVisible(bar) || !GetWindowRect(bar, &r) || !InflateRect(&r, 1, 1) || !IntersectRect(&both, &client, &r))
            continue;
         /* A full-screen window lies above the taskbar and must be drawn whole. */
         bool covered = false;
         for (HWND top = GetWindow(GetAncestor(wnd, GA_ROOT), GW_HWNDPREV); top && !covered; top = GetWindow(top, GW_HWNDPREV))
            covered = top == bar;
         if (covered) {
            ExcludeClipRect(dc, both.left - origin.x, both.top - origin.y, both.right - origin.x, both.bottom - origin.y);
            skipped = true;
         }
      }
   }
   return skipped;
}
#endif
