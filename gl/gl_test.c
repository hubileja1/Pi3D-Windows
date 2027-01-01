/* OpenGL on VideoCore VII, checked pixel by pixel. Uses the opengl32.dll beside the program.
 *   gl_test [info|draw|chain|cube|geometry|window ...]
 * SPDX-License-Identifier: MIT */
#include <windows.h>
#include <psapi.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GLF(X) X(PFNGLCREATESHADERPROC, CreateShader) X(PFNGLSHADERSOURCEPROC, ShaderSource) X(PFNGLCOMPILESHADERPROC, CompileShader) \
 X(PFNGLGETSHADERIVPROC, GetShaderiv) X(PFNGLGETSHADERINFOLOGPROC, GetShaderInfoLog) X(PFNGLCREATEPROGRAMPROC, CreateProgram) \
 X(PFNGLATTACHSHADERPROC, AttachShader) X(PFNGLLINKPROGRAMPROC, LinkProgram) X(PFNGLGETPROGRAMIVPROC, GetProgramiv) \
 X(PFNGLUSEPROGRAMPROC, UseProgram) X(PFNGLGETUNIFORMLOCATIONPROC, GetUniformLocation) X(PFNGLUNIFORM4FPROC, Uniform4f) \
 X(PFNGLBINDATTRIBLOCATIONPROC, BindAttribLocation) X(PFNGLGENBUFFERSPROC, GenBuffers) X(PFNGLBINDBUFFERPROC, BindBuffer) \
 X(PFNGLBUFFERDATAPROC, BufferData) X(PFNGLVERTEXATTRIBPOINTERPROC, VertexAttribPointer) \
 X(PFNGLENABLEVERTEXATTRIBARRAYPROC, EnableVertexAttribArray) X(PFNGLGENVERTEXARRAYSPROC, GenVertexArrays) \
 X(PFNGLBINDVERTEXARRAYPROC, BindVertexArray) X(PFNGLGENFRAMEBUFFERSPROC, GenFramebuffers) X(PFNGLBINDFRAMEBUFFERPROC, BindFramebuffer) \
 X(PFNGLFRAMEBUFFERTEXTURE2DPROC, FramebufferTexture2D) X(PFNGLGENRENDERBUFFERSPROC, GenRenderbuffers) \
 X(PFNGLBINDRENDERBUFFERPROC, BindRenderbuffer) X(PFNGLRENDERBUFFERSTORAGEPROC, RenderbufferStorage) \
 X(PFNGLFRAMEBUFFERRENDERBUFFERPROC, FramebufferRenderbuffer) X(PFNGLCHECKFRAMEBUFFERSTATUSPROC, CheckFramebufferStatus)
#define X(t, n) static t gl##n;
GLF(X)
#undef X

enum { W = 1920, H = 1080, NCX = 200, NCY = 150 };
static HWND wnd;
static HDC dc;
static GLuint prog, tex[2], vao;
static GLint u_pos, u_col;
static unsigned char *px;

static double now(void)
{
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c);
    return (double)c.QuadPart / f.QuadPart;
}
static int want(int argc, char **argv, const char *n)
{
    for (int i = 1; i < argc; i++) if (!strcmp(argv[i], n)) return 1;
    return argc == 1;
}
static int near_px(const unsigned char *b, int x, int y, int r, int g, int bl)
{
    const unsigned char *q = b + 4 * (y * W + x);
    if (abs(q[0] - r) <= 2 && abs(q[1] - g) <= 2 && abs(q[2] - bl) <= 2) return 0;
    printf("     pixel %d,%d is %d,%d,%d, expected %d,%d,%d\n", x, y, q[0], q[1], q[2], r, g, bl);
    return 1;
}
static GLuint shader(GLenum type, const char *src)
{
    GLint ok;
    char log[2000];
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { glGetShaderInfoLog(s, sizeof(log), NULL, log); printf("FAIL shader: %s\n", log); exit(2); }
    return s;
}
static void setup(void)
{
    static const float v[] = { -.5f, -.5f, 0, 0,  .5f, -.5f, 1, 0,  .5f, .5f, 1, 1,  -.5f, .5f, 0, 1 };
    static const unsigned short idx[] = { 0, 1, 2, 2, 3, 0 };
    static const unsigned char texels[2][16] = { { 255,0,0,255, 0,255,0,255, 0,0,255,255, 255,255,255,255 },
        { 255,255,255,255, 255,255,255,255, 255,255,255,255, 255,255,255,255 } };
    GLuint b[2];
    GLint ok;
    prog = glCreateProgram();
    glAttachShader(prog, shader(GL_VERTEX_SHADER, "#version 140\nin vec2 p; in vec2 t; out vec2 uv; uniform vec4 pos;\n"
        "void main() { uv = t; gl_Position = vec4(p * pos.w + pos.xy, pos.z, 1.0); }\n"));
    glAttachShader(prog, shader(GL_FRAGMENT_SHADER, "#version 140\nin vec2 uv; out vec4 o; uniform sampler2D s; uniform vec4 col;\n"
        "void main() { o = texture(s, uv) * col; }\n"));
    glBindAttribLocation(prog, 0, "p"); glBindAttribLocation(prog, 1, "t");
    glLinkProgram(prog);
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) { puts("FAIL link"); exit(2); }
    glUseProgram(prog);
    u_pos = glGetUniformLocation(prog, "pos"); u_col = glGetUniformLocation(prog, "col");
    glGenVertexArrays(1, &vao); glBindVertexArray(vao);
    glGenBuffers(2, b);
    glBindBuffer(GL_ARRAY_BUFFER, b[0]); glBufferData(GL_ARRAY_BUFFER, sizeof(v), v, GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, b[1]); glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(idx), idx, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 2, GL_FLOAT, 0, 16, 0); glVertexAttribPointer(1, 2, GL_FLOAT, 0, 16, (void *)8);
    glEnableVertexAttribArray(0); glEnableVertexAttribArray(1);
    glGenTextures(2, tex);
    for (int i = 0; i < 2; i++) {
        glBindTexture(GL_TEXTURE_2D, tex[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels[i]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    }
    glViewport(0, 0, W, H);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    px = malloc(W * H * 4);
}
static void quad(float x, float y, float z, float s, float r, float g, float b, float a)
{
    glUniform4f(u_pos, x, y, z, s); glUniform4f(u_col, r, g, b, a);
    glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, 0);
}
/* Off-screen target with depth, so the picture does not depend on the window. */
static void target(void)
{
    GLuint f, t, d;
    glGenFramebuffers(1, &f); glBindFramebuffer(GL_FRAMEBUFFER, f);
    glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t, 0);
    glGenRenderbuffers(1, &d); glBindRenderbuffer(GL_RENDERBUFFER, d);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, W, H);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, d);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) { puts("FAIL framebuffer"); exit(2); }
}
#define NX(f) ((int)(((f) + 1) * W / 2))
#define NY(f) ((int)(((f) + 1) * H / 2))
static int t_draw(void)
{
    int bad = 0;
    target();
    glEnable(GL_DEPTH_TEST); glEnable(GL_BLEND);
    glClearColor(0, 0, .25f, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glBindTexture(GL_TEXTURE_2D, tex[0]);
    quad(0, 0, 0, 1, 1, 1, 1, 1);              /* A: middle */
    quad(.5f, 0, .4f, 1, 1, 1, 1, 1);          /* B: right, behind A */
    quad(-.5f, 0, -.4f, 1, 1, 1, 1, .5f);      /* C: left, half transparent, in front */
    glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px);
    bad += near_px(px, 5, 5, 0, 0, 64);
    bad += near_px(px, NX(.25f), NY(-.25f), 0, 255, 0) + near_px(px, NX(.25f), NY(.25f), 255, 255, 255);
    bad += near_px(px, NX(.75f), NY(-.25f), 0, 255, 0) + near_px(px, NX(.1f), NY(.25f), 255, 255, 255);
    bad += near_px(px, NX(-.75f), NY(-.25f), 128, 0, 32) + near_px(px, NX(-.75f), NY(.25f), 0, 0, 160);
    bad += near_px(px, NX(-.25f), NY(-.25f), 128, 128, 0) + near_px(px, NX(-.25f), NY(.25f), 128, 128, 255);
    bad += glGetError() != 0;
    printf("%s draw: GLSL, texture, VBO, FBO, depth, blending, %d wrong\n", bad ? "FAIL" : "PASS", bad);
    return bad != 0;
}
static int t_chain(void)
{
    int bad = 0;
    target();
    glDisable(GL_DEPTH_TEST); glDisable(GL_BLEND);
    glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
    glBindTexture(GL_TEXTURE_2D, tex[1]);
    double t = now();
    for (int i = 0; i < NCX * NCY; i++)
        quad((i % NCX + .5f) * 2 / NCX - 1, (i / NCX + .5f) * 2 / NCY - 1, 0, 2.0f / NCX, (i & 255) / 255.f, (i >> 8) / 255.f, .5f, 1);
    double rec = now() - t;
    glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px);
    for (int i = 0; i < NCX * NCY && bad < 10; i++)
        bad += near_px(px, (int)((i % NCX + .5f) * W / NCX), (int)((i / NCX + .5f) * H / NCY), i & 255, i >> 8, 128);
    printf("%s chain: %d draws in %.0f ms, %d wrong\n", bad ? "FAIL" : "PASS", NCX * NCY, rec * 1000, bad);
    return bad != 0;
}
/* Cube map filtering across an edge, and a geometry shader with instancing (GL 3.2 and 3.3). */
static GLuint program(const char *v, const char *g, const char *f)
{
    GLint ok;
    GLuint p = glCreateProgram();
    glAttachShader(p, shader(GL_VERTEX_SHADER, v));
    if (g) glAttachShader(p, shader(GL_GEOMETRY_SHADER, g));
    glAttachShader(p, shader(GL_FRAGMENT_SHADER, f));
    glLinkProgram(p);
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) { puts("FAIL link"); exit(2); }
    return p;
}
static int t_cube(void)
{
    static const char *full = "#version 140\nout vec2 uv; void main() { uv = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2); gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0); }\n";
    GLuint t, p = program(full, NULL, "#version 140\nin vec2 uv; out vec4 o; uniform samplerCube s;\n"
        /* left half: middle of +X; right half: exactly on the edge between +X and +Y */
        "void main() { o = texture(s, uv.x < 0.5 ? vec3(1.0, 0.0, 0.0) : vec3(1.0, 1.0, 0.0)); }\n");
    glGenTextures(1, &t); glBindTexture(GL_TEXTURE_CUBE_MAP, t);
    for (int f = 0; f < 6; f++) {
        unsigned char d[4 * 4 * 4];
        for (int i = 0; i < 16; i++) { d[i * 4] = f == 0 ? 200 : 0; d[i * 4 + 1] = f == 2 ? 200 : 0; d[i * 4 + 2] = 0; d[i * 4 + 3] = 255; }
        glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + f, 0, GL_RGBA8, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, d);
    }
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
    target();
    glDisable(GL_DEPTH_TEST); glDisable(GL_BLEND);
    glUseProgram(p);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px);
    int bad = near_px(px, W / 4, H / 2, 200, 0, 0) + near_px(px, W * 3 / 4, H / 2, 100, 100, 0);
    glUseProgram(prog);
    while (glGetError()) ;       /* the enable is unknown before GL 3.2 */
    printf("%s cube: filtering across a cube map edge, %d wrong\n", bad ? "FAIL" : "PASS", bad);
    return bad != 0;
}
static int t_geometry(void)
{
    PFNGLDRAWARRAYSINSTANCEDPROC draw = (void *)wglGetProcAddress("glDrawArraysInstanced");
    GLint major = 0, minor = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &major); glGetIntegerv(GL_MINOR_VERSION, &minor);
    if (major * 10 + minor < 32) { puts("SKIP geometry: needs APR_GL=3.3"); return 0; }
    GLuint p = program("#version 150\nflat out int id; void main() { id = gl_InstanceID; gl_Position = vec4((float(gl_InstanceID) + 0.5) / 8.0 * 2.0 - 1.0, 0.0, 0.0, 1.0); }\n",
        "#version 150\nlayout(points) in; layout(triangle_strip, max_vertices = 4) out; flat in int id[]; flat out int c;\n"
        "void main() { for (int i = 0; i < 4; i++) { c = id[0]; gl_Position = gl_in[0].gl_Position + vec4((i & 1) == 0 ? -0.1 : 0.1, (i & 2) == 0 ? -0.5 : 0.5, 0.0, 0.0); EmitVertex(); } }\n",
        "#version 150\nflat in int c; out vec4 o; void main() { o = vec4(float(c) * 30.0 / 255.0, 1.0, 0.0, 1.0); }\n");
    target();
    glDisable(GL_DEPTH_TEST); glDisable(GL_BLEND);
    glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
    glUseProgram(p);
    draw(GL_POINTS, 0, 1, 8);
    glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px);
    int bad = glGetError() != 0;
    for (int i = 0; i < 8; i++) bad += near_px(px, W * (2 * i + 1) / 16, H / 2, i * 30, 255, 0) + near_px(px, W * (2 * i + 1) / 16, H / 8, 0, 0, 0);
    for (int i = 0; i < 7; i++) bad += near_px(px, W * (i + 1) / 8, H / 2, 0, 0, 0);
    glUseProgram(prog);
    printf("%s geometry: geometry shader, 8 instances, %d wrong\n", bad ? "FAIL" : "PASS", bad);
    return bad != 0;
}
static int t_window(void)
{
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDisable(GL_DEPTH_TEST); glDisable(GL_BLEND);
    glBindTexture(GL_TEXTURE_2D, tex[0]);
    BOOL (WINAPI *interval)(int) = (void *)wglGetProcAddress("wglSwapIntervalEXT");
    if (interval) interval(0);
    int frames = 0;
    double t0 = now(), el;
    do {
        glClearColor((frames % 200) / 255.f, 0, .25f, 1);      /* differs every frame, so stale data shows */
        glClear(GL_COLOR_BUFFER_BIT);
        for (int k = 0; k < 100; k++)
            quad(((k % 10) + .5f) / 5 - 1, ((k / 10) + .5f) / 5 - 1, 0, .1f + .05f * ((frames + k) % 20) / 20, 1, 1, 1, 1);
        SwapBuffers(dc);
        MSG m;
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        frames++;
        el = now() - t0;
    } while (el < 3);
    Sleep(150);
    HDC w = GetDC(wnd), mem = CreateCompatibleDC(w);
    HBITMAP bm = CreateCompatibleBitmap(w, W, H);
    HGDIOBJ old = SelectObject(mem, bm);
    BitBlt(mem, 0, 0, W, H, w, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    BITMAPINFO bi = { .bmiHeader = { sizeof(BITMAPINFOHEADER), W, -H, 1, 32, BI_RGB } };
    unsigned *shot = (unsigned *)px;
    GetDIBits(w, bm, 0, H, shot, &bi, DIB_RGB_COLORS);
    const unsigned set[5] = { (unsigned)((frames - 1) % 200) << 16 | 64, 0xff0000, 0xff00, 0xff, 0xffffff };
    unsigned seen[5] = { 0 }, wrong = 0;
    for (int p = 0; p < W * H; p++) {
        int k = 0;
        while (k < 5 && (shot[p] & 0xffffff) != set[k]) k++;
        if (k < 5) seen[k]++; else wrong++;
    }
    DeleteObject(bm); DeleteDC(mem); ReleaseDC(wnd, w);
    /* GL's row 0 is the bottom: the red texel must be below the blue one. */
    const int cell = H / 20, up = (shot[(H - cell + 4) * W + W / 20 - 4] & 0xffffff) == 0xff0000;
    const int ok = !wrong && seen[0] && seen[1] && seen[2] && seen[3] && seen[4] && up;
    printf("%s window: %d frames, %.1f fps, %u wrong window pixels%s\n", ok ? "PASS" : "FAIL", frames, frames / el, wrong, up ? "" : ", upside down");
    return !ok;
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW wc = { .style = CS_OWNDC, .lpfnWndProc = DefWindowProcW, .hInstance = GetModuleHandleW(NULL), .lpszClassName = L"apr_gl_test" };
    RegisterClassW(&wc);
    wnd = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, wc.lpszClassName, L"APR GL", WS_POPUP, 0, 0, W, H, NULL, NULL, wc.hInstance, NULL);
    ShowWindow(wnd, SW_SHOWNOACTIVATE);
    dc = GetDC(wnd);
    PIXELFORMATDESCRIPTOR pf = { .nSize = sizeof(pf), .nVersion = 1, .dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER,
        .iPixelType = PFD_TYPE_RGBA, .cColorBits = 32, .cDepthBits = 24 };
    const int f = ChoosePixelFormat(dc, &pf);
    if (!f || !SetPixelFormat(dc, f, &pf)) { printf("FAIL pixel format %d, error %lu\n", f, GetLastError()); return 1; }
    HGLRC rc = wglCreateContext(dc);
    if (!rc || !wglMakeCurrent(dc, rc)) { printf("FAIL context, error %lu\n", GetLastError()); return 1; }
    /* APR_GL=3.3 asks for that core profile, as newer games do. */
    char ver[16];
    if (GetEnvironmentVariableA("APR_GL", ver, sizeof(ver))) {
        HGLRC (WINAPI *create)(HDC, HGLRC, const int *) = (void *)wglGetProcAddress("wglCreateContextAttribsARB");
        const int at[] = { 0x2091 /* major */, ver[0] - '0', 0x2092 /* minor */, ver[2] - '0', 0x9126 /* profile */, 1 /* core */, 0 };
        HGLRC core = create ? create(dc, NULL, at) : NULL;
        if (!core || !wglMakeCurrent(dc, core)) { printf("FAIL no core profile %s, error %lx\n", ver, GetLastError()); return 1; }
        wglDeleteContext(rc);
        rc = core;
    }
    const char *ren = (const char *)glGetString(GL_RENDERER);
    printf("GL %s | %s | %s | GLSL %s\n", glGetString(GL_VERSION), glGetString(GL_VENDOR), ren, glGetString(GL_SHADING_LANGUAGE_VERSION));
    if (!ren || !strstr(ren, "V3D")) { puts("FAIL not the VideoCore driver"); return 1; }
#define X(t, n) if (!(gl##n = (t)(void *)wglGetProcAddress("gl" #n))) { puts("FAIL missing gl" #n); return 1; }
    GLF(X)
#undef X
    int fail = 0;
    setup();
    if (want(argc, argv, "draw")) fail |= t_draw();
    if (want(argc, argv, "chain")) fail |= t_chain();
    if (want(argc, argv, "cube")) fail |= t_cube();
    if (want(argc, argv, "geometry")) fail |= t_geometry();
    if (want(argc, argv, "window")) fail |= t_window();
    HMODULE mod[512];
    DWORD need = 0;
    K32EnumProcessModules(GetCurrentProcess(), mod, sizeof(mod), &need);
    for (DWORD i = 0; i < need / sizeof(mod[0]); i++) {
        static const char *bad[] = { "d3d9", "d3d10", "d3d11", "d3d12", "vc7umd", "swiftshader" };
        char n[MAX_PATH];
        if (!K32GetModuleBaseNameA(GetCurrentProcess(), mod[i], n, sizeof(n))) continue;
        for (int b = 0; b < 6; b++) if (strstr(_strlwr(n), bad[b])) { printf("FAIL unexpected module %s\n", n); fail = 1; }
    }
    wglMakeCurrent(NULL, NULL);
    wglDeleteContext(rc);
    puts(fail ? "RESULT FAIL" : "RESULT PASS");
    return fail ? 7 : 0;
}
