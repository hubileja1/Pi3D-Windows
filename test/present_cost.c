/* Experiment, not part of the driver: what does showing a finished Full HD frame cost
 * through GDI (what the driver does) and through a DXGI flip swapchain?
 *   present_cost --apr-manifest FILE LAYERS SECONDS mode...
 * LAYERS full-screen quads per frame are drawn by the APR Vulkan driver off screen, two
 * frames in flight; 0 = no Vulkan load, 18 frames per second. Shown pictures come from CPU
 * memory in every mode, so modes differ only in how they are shown.
 *   none    nothing is shown (static window)
 *   gdi     SetDIBitsToDevice, as in wsi_apr_win32.c
 *   update  DXGI flip, UpdateSubresource into the back buffer
 *   staging DXGI flip, memcpy to a staging texture + CopyResource
 *   clear   DXGI flip, back buffer only cleared: lower bound, as if V3D drew into it
 * A mode ending in +bar leaves the taskbar above the window, as when the window is not in
 * the foreground; its 1920x48 pixels are then reported as wrong.
 * A mode ending in +wide uses a 1921 pixel wide window and swapchain, like Minecraft's full screen.
 * SPDX-License-Identifier: MIT */
#define main vk_features_main
#define CY chain_cy        /* CY is also a Windows type */
#include "vk_features.c"
#undef main
#undef CY
#define COBJMACROS
#include <d3d11.h>
#include <dxgi1_3.h>
#include <pdh.h>
#include <pdhmsg.h>

#define HR(x) do { HRESULT h_ = (x); if (FAILED(h_)) { printf("FAIL %s = %08lx (line %d)\n", #x, (unsigned long)h_, __LINE__); exit(3); } } while (0)

/* ---- GPU running time of every process, from the Windows "GPU Engine" counters ---- */
typedef struct { DWORD pid; double ms; } Use;
static PDH_HQUERY query;
static PDH_HCOUNTER counter;
static int gpu_use(Use *u, int max)
{
    DWORD size = 0, n = 0, c = 0;
    if (PdhCollectQueryData(query)) return 0;
    if (PdhGetRawCounterArrayW(counter, &size, &n, NULL) != (PDH_STATUS)PDH_MORE_DATA) return 0;
    PDH_RAW_COUNTER_ITEM_W *it = malloc(size);
    if (PdhGetRawCounterArrayW(counter, &size, &n, it)) n = 0;
    for (DWORD i = 0; i < n; i++) {
        DWORD pid;
        if (swscanf(it[i].szName, L"pid_%lu", &pid) != 1) continue;
        DWORD k = 0;
        while (k < c && u[k].pid != pid) k++;
        if (k == c) { if ((int)c == max) continue; u[c++] = (Use){ pid, 0 }; }
        u[k].ms += it[i].RawValue.FirstValue / 1e4;
    }
    free(it);
    return c;
}
static double used(const Use *u, int n, DWORD pid) { for (int i = 0; i < n; i++) if (u[i].pid == pid) return u[i].ms; return 0; }
static DWORD dwm_pid(void)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(FindWindowW(L"Dwm", NULL), &pid);
    return pid;
}

/* ---- pictures ---- */
enum { PICS = 4 };
static uint32_t *pic[PICS];
static uint32_t pic_px(int k, int x, int y) { return 0xff000000u | (uint32_t)(40 + k * 60) << 16 | (x * 255 / W) << 8 | (y * 255 / H); }

/* ---- Vulkan load ---- */
static VkCommandBuffer cb[2];
static VkFence fence[2];
static void load_submit(int i, Img t, int layers)
{
    cmd = cb[i];
    begin();
    barrier(t.i, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    pass_begin(t.v, W, H);
    tex_set(0);
    for (int k = 0; k < layers; k++) quad(0, 0, .9f - .8f * k / layers, 2, 1, 1, 1, .5f);
    vkCmdEndRendering(cmd);
    CK(vkEndCommandBuffer(cmd));
    CK(vkQueueSubmit(queue, 1, &(VkSubmitInfo){ S(SUBMIT_INFO), .commandBufferCount = 1, .pCommandBuffers = &cmd }, fence[i]));
}

static int run(const char *name, int layers, double secs, Img t)
{
    char mode[16];
    snprintf(mode, sizeof(mode), "%s", name);
    char *plus = strchr(mode, '+');
    const int bar = plus && !strcmp(plus, "+bar");
    const int ww = W + (plus && !strcmp(plus, "+wide"));
    if (plus) *plus = 0;
    const int gdi = !strcmp(mode, "gdi"), upd = !strcmp(mode, "update"), stg = !strcmp(mode, "staging"), clr = !strcmp(mode, "clear");
    const int dxgi = upd || stg || clr;
    if (!gdi && !dxgi && strcmp(mode, "none")) { printf("unknown mode %s\n", mode); return 1; }
    HWND wnd = CreateWindowExW(bar ? WS_EX_NOACTIVATE : WS_EX_TOPMOST, L"apr_present_cost", L"APR present cost", WS_POPUP, 0, 0, ww, H, NULL, NULL, GetModuleHandleW(NULL), NULL);
    ShowWindow(wnd, bar ? SW_SHOWNOACTIVATE : SW_SHOW); if (!bar) { SetWindowPos(wnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE); SetForegroundWindow(wnd); }
    HDC dc = GetDC(wnd);
    const BITMAPINFO bi = { .bmiHeader = { sizeof(BITMAPINFOHEADER), W, -H, 1, 32, BI_RGB } };

    ID3D11Device *d = NULL; ID3D11DeviceContext *c = NULL; IDXGISwapChain1 *sc = NULL; ID3D11Texture2D *st[3] = { 0 };
    if (dxgi) {
        IDXGIDevice *xd; IDXGIAdapter *ad; IDXGIFactory2 *f; DXGI_ADAPTER_DESC ds;
        HR(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, D3D11_CREATE_DEVICE_BGRA_SUPPORT, NULL, 0, D3D11_SDK_VERSION, &d, NULL, &c));
        HR(ID3D11Device_QueryInterface(d, &IID_IDXGIDevice, (void **)&xd));
        HR(IDXGIDevice_GetAdapter(xd, &ad)); HR(IDXGIAdapter_GetDesc(ad, &ds));
        if (ds.VendorId != 0x4D435242) { puts("FAIL not the VideoCore adapter"); exit(3); }
        HR(IDXGIAdapter_GetParent(ad, &IID_IDXGIFactory2, (void **)&f));
        DXGI_SWAP_CHAIN_DESC1 sd = { .Width = ww, .Height = H, .Format = DXGI_FORMAT_B8G8R8A8_UNORM, .SampleDesc = { 1, 0 },
            .BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT, .BufferCount = 3, .SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD,
            .AlphaMode = DXGI_ALPHA_MODE_IGNORE, .Scaling = DXGI_SCALING_NONE };
        HR(IDXGIFactory2_CreateSwapChainForHwnd(f, (IUnknown *)d, wnd, &sd, NULL, NULL, &sc));
        for (int i = 0; stg && i < 3; i++)
            HR(ID3D11Device_CreateTexture2D(d, (&(D3D11_TEXTURE2D_DESC){ W, H, 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM, { 1, 0 }, D3D11_USAGE_STAGING, 0,
                D3D11_CPU_ACCESS_WRITE, 0 }), NULL, &st[i]));
        IDXGIFactory2_Release(f); IDXGIAdapter_Release(ad); IDXGIDevice_Release(xd);
    }

    Use a[256], b[256];
    int na = 0, nb, frames = 0, shown = 0;
    double t0 = 0, el, show = 0, start = now(), next = start, worst = 0;
    if (layers) load_submit(0, t, layers);
    for (;;) {
        const int i = shown & 1;
        if (layers) {
            CK(vkWaitForFences(dev, 1, &fence[i], 1, UINT64_MAX));
            CK(vkResetFences(dev, 1, &fence[i]));
            /* The other slot was submitted one round ago, except in the first round. */
            load_submit(shown ? i : 1, t, layers);
            if (!shown) load_submit(0, t, layers);
        } else {
            next += 1 / 18.;
            double left = next - now();
            if (left > 0) Sleep((DWORD)(left * 1000));
        }
        const int k = shown % PICS;
        double s = now();
        if (gdi) {
            if (!SetDIBitsToDevice(dc, 0, 0, W, H, 0, 0, 0, H, pic[k], &bi, DIB_RGB_COLORS)) { puts("FAIL SetDIBitsToDevice"); exit(3); }
            GdiFlush();
        } else if (dxgi) {
            ID3D11Texture2D *bb;
            HR(IDXGISwapChain1_GetBuffer(sc, 0, &IID_ID3D11Texture2D, (void **)&bb));
            if (upd) ID3D11DeviceContext_UpdateSubresource(c, (ID3D11Resource *)bb, 0, (&(D3D11_BOX){ 0, 0, 0, W, H, 1 }), pic[k], W * 4, 0);
            if (stg) {
                D3D11_MAPPED_SUBRESOURCE m;
                ID3D11Resource *r0 = (ID3D11Resource *)st[shown % 3];
                HR(ID3D11DeviceContext_Map(c, r0, 0, D3D11_MAP_WRITE, 0, &m));
                for (int y = 0; y < H; y++) memcpy((char *)m.pData + y * m.RowPitch, pic[k] + y * W, W * 4);
                ID3D11DeviceContext_Unmap(c, r0, 0);
                ID3D11DeviceContext_CopySubresourceRegion(c, (ID3D11Resource *)bb, 0, 0, 0, 0, r0, 0, NULL);
            }
            if (clr) {
                ID3D11RenderTargetView *v;
                HR(ID3D11Device_CreateRenderTargetView(d, (ID3D11Resource *)bb, NULL, &v));
                ID3D11DeviceContext_ClearRenderTargetView(c, v, ((const float[4]){ (40 + k * 60) / 255.f, 0, 0, 1 }));
                ID3D11RenderTargetView_Release(v);
            }
            ID3D11Texture2D_Release(bb);
            HR(IDXGISwapChain1_Present(sc, 0, 0));
        }
        s = now() - s;
        shown++;
        if (t0) { show += s; frames++; if (s > worst) worst = s; }
        else if (now() - start > 1.5) { na = gpu_use(a, 256); t0 = now(); }      /* settled */
        MSG m;
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        if (t0 && now() - t0 >= secs) break;
    }
    nb = gpu_use(b, 256);
    el = now() - t0;
    if (layers) vkDeviceWaitIdle(dev);
    for (int i = 0; layers && i < 2; i++) CK(vkResetFences(dev, 1, &fence[i]));

    const char *how = "-";
    IDXGISwapChainMedia *md;
    if (dxgi && SUCCEEDED(IDXGISwapChain1_QueryInterface(sc, &IID_IDXGISwapChainMedia, (void **)&md))) {
        DXGI_FRAME_STATISTICS_MEDIA fs;
        static const char *n[] = { "composed", "overlay", "direct", "composition failure" };
        HRESULT h = IDXGISwapChainMedia_GetFrameStatisticsMedia(md, &fs);
        how = SUCCEEDED(h) && (unsigned)fs.CompositionMode < 4 ? n[fs.CompositionMode] : "unknown";
        IDXGISwapChainMedia_Release(md);
    }
    /* Did the last picture really reach the screen? */
    Sleep(250);
    unsigned wrong = 0;
    if (gdi || dxgi) {
        HDC sdc = GetDC(NULL), mem = CreateCompatibleDC(sdc);
        HBITMAP bm = CreateCompatibleBitmap(sdc, W, H);
        HGDIOBJ old = SelectObject(mem, bm);
        BitBlt(mem, 0, 0, W, H, sdc, 0, 0, SRCCOPY);
        SelectObject(mem, old);
        uint32_t *shot = calloc(W * H, 4);
        GetDIBits(sdc, bm, 0, H, shot, (BITMAPINFO *)&bi, DIB_RGB_COLORS);
        const int k = (shown - 1) % PICS;
        for (int p = 0; p < W * H; p++) {
            const uint32_t w = clr ? (uint32_t)(40 + k * 60) << 16 : pic_px(k, p % W, p / W) & 0xffffff;
            wrong += (shot[p] & 0xffffff) != w;
        }
        free(shot); DeleteObject(bm); DeleteDC(mem); ReleaseDC(NULL, sdc);
    }
    const DWORD me = GetCurrentProcessId(), dw = dwm_pid();
    double own = used(b, nb, me) - used(a, na, me), dwm = used(b, nb, dw) - used(a, na, dw), rest = 0;
    for (int i = 0; i < nb; i++) if (b[i].pid != me && b[i].pid != dw) { double x = b[i].ms - used(a, na, b[i].pid); if (x > 0) rest += x; }
    printf("%-11s %5.2f fps | GPU own %4.1f%% %5.2f ms/frame, DWM %4.1f%% %5.2f ms/frame, others %4.1f%% | show %.2f ms (max %.1f) | %s, %u wrong pixels\n",
           name, frames / el, own / el / 10, own / frames, dwm / el / 10, dwm / frames, rest / el / 10, show * 1000 / frames, worst * 1000, how, wrong);

    for (int i = 0; i < 3; i++) if (st[i]) ID3D11Texture2D_Release(st[i]);
    if (dxgi) { ID3D11DeviceContext_ClearState(c); IDXGISwapChain1_Release(sc); ID3D11DeviceContext_Flush(c); ID3D11DeviceContext_Release(c); ID3D11Device_Release(d); }
    ReleaseDC(wnd, dc);
    DestroyWindow(wnd);
    return 0;
}

int main(int argc, char **argv)
{
    char dll[MAX_PATH];
    int fail = open_instance(argc, argv, dll);
    if (fail) return fail;
    if (argc < 6) { puts("usage: --apr-manifest FILE LAYERS SECONDS mode..."); return 1; }
    const int layers = atoi(argv[3]);
    const VkPhysicalDeviceVulkan13Features f13 = { S(PHYSICAL_DEVICE_VULKAN_1_3_FEATURES), .dynamicRendering = 1 };
    open_device(&f13, NULL, 0, NULL);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW wc = { .lpfnWndProc = DefWindowProcW, .hInstance = GetModuleHandleW(NULL), .lpszClassName = L"apr_present_cost" };
    RegisterClassW(&wc);
    if (PdhOpenQueryW(NULL, 0, &query) || PdhAddEnglishCounterW(query, L"\\GPU Engine(*)\\Running Time", 0, &counter)) { puts("FAIL no GPU counters"); return 1; }
    for (int k = 0; k < PICS; k++) {
        pic[k] = malloc(W * H * 4);
        for (int p = 0; p < W * H; p++) pic[k][p] = pic_px(k, p % W, p / W);
    }
    draw_init(VK_FORMAT_R8G8B8A8_UNORM);
    VkCommandPool rp;       /* command buffers are re-recorded one by one */
    CK(vkCreateCommandPool(dev, &(VkCommandPoolCreateInfo){ S(COMMAND_POOL_CREATE_INFO), .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT }, NULL, &rp));
    CK(vkAllocateCommandBuffers(dev, &(VkCommandBufferAllocateInfo){ S(COMMAND_BUFFER_ALLOCATE_INFO), .commandPool = rp, .commandBufferCount = 2 }, cb));
    for (int i = 0; i < 2; i++) CK(vkCreateFence(dev, &(VkFenceCreateInfo){ S(FENCE_CREATE_INFO) }, NULL, &fence[i]));
    Img t = img(W, H, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    printf("load: %d layers\n", layers);
    for (int i = 5; i < argc; i++) fail |= run(argv[i], layers, atof(argv[4]), t);
    return fail;
}
