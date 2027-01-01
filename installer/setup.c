/* Pi3DSetup.exe: installs Pi3D: Vulkan and OpenGL, and optionally RasPutWin's Direct3D 11 driver.
 *   Pi3DSetup                     window; asks for administrator rights only when something is installed
 *   Pi3DSetup /uninstall          removes Pi3D after a question
 *   Pi3DSetup /state              prints what was detected
 *   Pi3DSetup /check [v][g][d][t][p]    unpacks to a temporary folder and prints the steps, changes nothing
 *   Pi3DSetup /simulate:no-gpu|no-rasputwin|no-testsigning|secure-boot    shows the window for such a PC; cannot install
 * The elevated copy of itself runs with /apply and the same letters, or /remove.
 * v Vulkan, g OpenGL, d RasPutWin with Direct3D 11, t Windows test mode, p restore point.
 * Test mode is turned on only if it is off, needed for d, and confirmed in a question of its own.
 * SPDX-License-Identifier: MIT */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <commctrl.h>
#include <initguid.h>
#include <cfgmgr32.h>
#include <devpkey.h>
#include <bcrypt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#ifndef APR_VERSION
#define APR_VERSION "0"
#endif
#define WIDE2(x) L##x
#define WIDE(x) WIDE2(x)
#define PAYLOAD_ID 100
enum { VK = 1, GL = 2, D3D = 4, TEST = 8, RESTORE = 16 };

/* ---- texts ---- */
static BOOL pl;      /* English unless "Polski" is clicked under Advanced */
#define T(p, e) (pl ? L##p : L##e)

/* ---- what is on this computer ---- */
static struct { BOOL gpu, kernel, testsigning, secureboot, apr, simulated; WCHAR version[64]; } pc;
NTSTATUS NTAPI NtQuerySystemInformation(int, void *, ULONG, ULONG *);

static void detect(const WCHAR *simulate)
{
    WCHAR ids[2048] = L"", service[64] = L"";
    DEVINST dev;
    ULONG n = sizeof(service);
    memset(&pc, 0, sizeof(pc));
    if (CM_Get_Device_ID_ListW(L"ACPI\\BRCM2720", ids, 2048, CM_GETIDLIST_FILTER_ENUMERATOR | CM_GETIDLIST_FILTER_PRESENT) == CR_SUCCESS && ids[0] &&
        CM_Locate_DevNodeW(&dev, ids, CM_LOCATE_DEVNODE_NORMAL) == CR_SUCCESS) {
        pc.gpu = TRUE;
        if (CM_Get_DevNode_Registry_PropertyW(dev, CM_DRP_SERVICE, NULL, service, &n, 0) == CR_SUCCESS) pc.kernel = !_wcsicmp(service, L"vc7km");
        DEVPROPTYPE t;
        n = sizeof(pc.version) - sizeof(WCHAR);
        if (pc.kernel) CM_Get_DevNode_PropertyW(dev, &DEVPKEY_Device_DriverVersion, &t, (BYTE *)pc.version, &n, 0);
    }
    ULONG ci[2] = { sizeof(ci), 0 };
    if (NtQuerySystemInformation(103 /* SystemCodeIntegrityInformation */, ci, sizeof(ci), NULL) == 0) pc.testsigning = (ci[1] & 2) != 0;
    DWORD on = 0, size = sizeof(on);
    RegGetValueW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\SecureBoot\\State", L"UEFISecureBootEnabled", RRF_RT_REG_DWORD, NULL, &on, &size);
    pc.secureboot = on != 0;
    HKEY k;
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Pi3D", 0, KEY_READ, &k) ||
        /* the name until 26.3.2.3 */
        !RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\AprV3dv", 0, KEY_READ, &k)) { pc.apr = TRUE; RegCloseKey(k); }
    if (simulate) {
        pc.simulated = TRUE; pc.apr = FALSE;
        if (!wcscmp(simulate, L"no-gpu")) pc.gpu = pc.kernel = FALSE;
        if (!wcscmp(simulate, L"no-rasputwin")) pc.kernel = FALSE;
        if (!wcscmp(simulate, L"no-testsigning")) pc.kernel = pc.testsigning = FALSE;
        if (!wcscmp(simulate, L"secure-boot")) { pc.kernel = pc.testsigning = FALSE; pc.secureboot = TRUE; }
    }
}

/* ---- payload: SHA-256 of the unpacked data, its size (8 bytes), then the data compressed with LZMS ----
 * Unpacked: count (4), then for each file: name length in bytes (4), UTF-16 name, size (4), contents. */
typedef void *CMP;
BOOL WINAPI CreateDecompressor(DWORD, void *, CMP *);
BOOL WINAPI Decompress(CMP, const void *, SIZE_T, void *, SIZE_T, SIZE_T *);
BOOL WINAPI CloseDecompressor(CMP);

static BOOL write_file(const WCHAR *path, const void *p, DWORD n)
{
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    DWORD done = 0;
    if (f == INVALID_HANDLE_VALUE) return FALSE;
    const BOOL ok = WriteFile(f, p, n, &done, NULL) && done == n;
    CloseHandle(f);
    return ok;
}
static BOOL unpack(const WCHAR *dir)
{
    HRSRC r = FindResourceW(NULL, MAKEINTRESOURCEW(PAYLOAD_ID), (const WCHAR *)RT_RCDATA);
    const BYTE *z = r ? LockResource(LoadResource(NULL, r)) : NULL;
    const DWORD zn = r ? SizeofResource(NULL, r) : 0;
    if (!z || zn < 40) return FALSE;
    unsigned long long size;
    memcpy(&size, z + 32, 8);
    if (size > 1u << 30) return FALSE;
    BYTE *p = malloc((size_t)size), hash[32];
    CMP c;
    SIZE_T got = 0;
    BOOL ok = p && CreateDecompressor(5 /* LZMS */, NULL, &c);
    if (ok) { ok = Decompress(c, z + 40, zn - 40, p, (SIZE_T)size, &got) && got == size; CloseDecompressor(c); }
    ok = ok && !BCryptHash(BCRYPT_SHA256_ALG_HANDLE, NULL, 0, p, (ULONG)size, hash, 32) && !memcmp(hash, z, 32);
    /* The hash was good, so the layout is what build_setup.ps1 wrote. */
    DWORD count = 0, at = 4, n;
    if (ok) memcpy(&count, p, 4);
    while (ok && count--) {
        WCHAR path[MAX_PATH * 2], name[MAX_PATH] = L"";
        memcpy(&n, p + at, 4); memcpy(name, p + at + 4, n); at += 4 + n;
        memcpy(&n, p + at, 4); at += 4;
        swprintf(path, MAX_PATH * 2, L"%ls\\%ls", dir, name);
        WCHAR *slash = wcsrchr(path, L'\\');
        *slash = 0; CreateDirectoryW(path, NULL); *slash = L'\\';
        ok = write_file(path, p + at, n);
        at += n;
    }
    free(p);
    return ok;
}
/* Deletes a folder that this program filled. */
static void wipe(const WCHAR *dir)
{
    WCHAR from[MAX_PATH * 2] = { 0 };
    swprintf(from, MAX_PATH * 2 - 1, L"%ls", dir);
    SHFileOperationW(&(SHFILEOPSTRUCTW){ .wFunc = FO_DELETE, .pFrom = from, .fFlags = FOF_NO_UI });
}

/* ---- running the script ---- */
static DWORD run_script(const WCHAR *dir, const WCHAR *args, BOOL show_output)
{
    WCHAR sys[MAX_PATH], cmd[2048];
    GetSystemDirectoryW(sys, MAX_PATH);
    swprintf(cmd, 2048, L"\"%ls\\WindowsPowerShell\\v1.0\\powershell.exe\" -NoProfile -NonInteractive -ExecutionPolicy Bypass -File \"%ls\\apply.ps1\" -Version %ls%ls",
             sys, dir, WIDE(APR_VERSION), args);
    STARTUPINFOW si = { .cb = sizeof(si) };
    if (show_output) {
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE); si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
        SetHandleInformation(si.hStdOutput, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT); SetHandleInformation(si.hStdError, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    }
    /* A PowerShell 7 parent leaves its module path behind, which breaks Windows PowerShell. */
    SetEnvironmentVariableW(L"PSModulePath", NULL);
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(NULL, cmd, NULL, NULL, show_output, CREATE_NO_WINDOW, NULL, dir, &si, &pi)) return 1;
    DWORD code = 1;
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    return code;
}
static int parts_of(const WCHAR *s)
{
    return (s && wcschr(s, L'v') ? VK : 0) | (s && wcschr(s, L'g') ? GL : 0) | (s && wcschr(s, L'd') ? D3D : 0) |
        (s && wcschr(s, L't') ? TEST : 0) | (s && wcschr(s, L'p') ? RESTORE : 0);
}
static void script_args(int parts, WCHAR out[128])
{
    swprintf(out, 128, L"%ls%ls%ls%ls%ls", parts & VK ? L" -Vulkan" : L"", parts & GL ? L" -OpenGL" : L"", parts & D3D ? L" -Direct3D11" : L"",
             parts & TEST ? L" -TestMode" : L"", parts & RESTORE ? L" -RestorePoint" : L"");
}
static BOOL elevated(void)
{
    HANDLE t;
    TOKEN_ELEVATION e = { 0 };
    DWORD n;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) return FALSE;
    GetTokenInformation(t, TokenElevation, &e, sizeof(e), &n);
    CloseHandle(t);
    return e.TokenIsElevated != 0;
}
/* Only administrators can write here, so nobody can swap the script before it runs. */
static void home(WCHAR dir[MAX_PATH])
{
    PWSTR p = NULL;
    SHGetKnownFolderPath(&FOLDERID_ProgramFiles, 0, NULL, &p);
    swprintf(dir, MAX_PATH, L"%ls\\Pi3D", p);
    CoTaskMemFree(p);
}
static DWORD apply(int parts)
{
    static const WCHAR *sub[] = { L"vulkan", L"opengl", L"rasputwin", L"licenses" };
    WCHAR dir[MAX_PATH], self[MAX_PATH], path[MAX_PATH * 2], args[128];
    if (!elevated()) return 1;
    /* The elevated process judges the PC again and never trusts the window. */
    detect(NULL);
    if (!pc.gpu || !(parts & (VK | GL | D3D)) || (!pc.kernel && !(parts & D3D))) return 2;
    if (pc.testsigning || pc.kernel) parts &= ~TEST;
    if ((parts & D3D) && !pc.kernel && !pc.testsigning && (!(parts & TEST) || pc.secureboot)) return 2;
    home(dir);
    CreateDirectoryW(dir, NULL);
    for (int i = 0; i < 4; i++) { swprintf(path, MAX_PATH * 2, L"%ls\\%ls", dir, sub[i]); if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES) wipe(path); }
    if (!unpack(dir)) return 3;
    GetModuleFileNameW(NULL, self, MAX_PATH);
    swprintf(path, MAX_PATH * 2, L"%ls\\Pi3DSetup.exe", dir);
    if (_wcsicmp(self, path) && !CopyFileW(self, path, FALSE)) return 3;
    script_args(parts, args);
    return run_script(dir, args, FALSE);
}
static DWORD remove_all(void)
{
    WCHAR dir[MAX_PATH], path[MAX_PATH * 2];
    if (!elevated()) return 1;
    home(dir);
    CreateDirectoryW(dir, NULL);
    if (!unpack(dir)) return 3;
    const DWORD code = run_script(dir, L" -Remove", FALSE);
    if (code) return code;                                    /* keep the log */
    wipe(dir);
    /* This program is still running, so Windows deletes it at the restart. */
    swprintf(path, MAX_PATH * 2, L"%ls\\Pi3DSetup.exe", dir);
    MoveFileExW(path, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
    MoveFileExW(dir, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
    return 0;
}
/* Starts this program again as administrator. Windows asks the user. */
static DWORD run_elevated(HWND w, const WCHAR *args)
{
    WCHAR self[MAX_PATH];
    GetModuleFileNameW(NULL, self, MAX_PATH);
    SHELLEXECUTEINFOW e = { .cbSize = sizeof(e), .fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC, .hwnd = w, .lpVerb = L"runas", .lpFile = self, .lpParameters = args };
    if (!ShellExecuteExW(&e)) return GetLastError() == ERROR_CANCELLED ? ERROR_CANCELLED : 1;
    DWORD code = 1;
    WaitForSingleObject(e.hProcess, INFINITE);
    GetExitCodeProcess(e.hProcess, &code);
    CloseHandle(e.hProcess);
    return code;
}

/* ---- window ---- */
enum { ID_VK = 10, ID_GL, ID_D3D, ID_TEST, ID_POINT, ID_RESTART, ID_INSTALL = 20, ID_REMOVE, ID_CLOSE, ID_MORE, ID_PLAN, ID_EXTRACT, ID_LOG, ID_LANG, WM_DONE = WM_APP };
enum { TITLE, STATE, NOTE_VK, NOTE_GL, NOTE_D3D, INFO, NOTE_TEST, NOTE_POINT, TEXTS };
enum { BOXES = 6, TOOL = 4, BTNS = 8 };     /* btn[TOOL..] are the advanced buttons */
static HWND win, text[TEXTS], box[BOXES], btn[BTNS], bar;
static HFONT font, bold, big;
static BOOL busy, removing, more;
static WCHAR job[32];

static int dp(int v) { return MulDiv(v, GetDpiForWindow(win), 96); }
static int text_height(HWND h, HFONT f, int w)
{
    WCHAR s[1200];
    RECT r = { 0, 0, w, 0 };
    HDC dc = GetDC(h);
    HGDIOBJ old = SelectObject(dc, f);
    GetWindowTextW(h, s, 1200);
    DrawTextW(dc, s, -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(dc, old); ReleaseDC(h, dc);
    return r.bottom;
}
static void layout(void)
{
    static const int order[] = { TITLE, STATE, 100, NOTE_VK, 101, NOTE_GL, 102, NOTE_D3D, INFO, 103, NOTE_TEST, 104, NOTE_POINT, 105 };
    if (font) { DeleteObject(font); DeleteObject(bold); DeleteObject(big); }
    LOGFONTW lf = { .lfHeight = -dp(12), .lfWeight = FW_NORMAL, .lfCharSet = DEFAULT_CHARSET, .lfQuality = CLEARTYPE_QUALITY, .lfFaceName = L"Segoe UI" };
    font = CreateFontIndirectW(&lf);
    lf.lfWeight = FW_SEMIBOLD; bold = CreateFontIndirectW(&lf);
    lf.lfHeight = -dp(20); big = CreateFontIndirectW(&lf);
    const int m = dp(24), w = dp(560) - 2 * m;
    int y = dp(20);
    for (unsigned i = 0; i < sizeof(order) / sizeof(order[0]); i++) {
        const int k = order[i];
        if (k >= 103 || k == NOTE_TEST || k == NOTE_POINT) {
            ShowWindow(k >= 100 ? box[k - 100] : text[k], more ? SW_SHOW : SW_HIDE);
            if (!more) continue;
        }
        if (k >= 100) {
            SendMessageW(box[k - 100], WM_SETFONT, (WPARAM)bold, FALSE);
            MoveWindow(box[k - 100], m, y, w, dp(22), TRUE);
            y += dp(22);
        } else {
            const int in = (k >= NOTE_VK && k <= NOTE_D3D) || k > INFO ? dp(20) : 0;
            HFONT f = k == TITLE ? big : font;
            SendMessageW(text[k], WM_SETFONT, (WPARAM)f, FALSE);
            const int h = text_height(text[k], f, w - in);
            MoveWindow(text[k], m + in, y, w - in, h, TRUE);
            y += h + dp(k == TITLE ? 8 : k == STATE || k == NOTE_D3D ? 18 : 12);
        }
    }
    for (int i = TOOL, x = m; i < BTNS; i++) {
        const int bw = (w - 3 * dp(8)) / 4;
        SendMessageW(btn[i], WM_SETFONT, (WPARAM)font, FALSE);
        ShowWindow(btn[i], more ? SW_SHOW : SW_HIDE);
        MoveWindow(btn[i], x, y + dp(6), bw, dp(28), TRUE);
        x += bw + dp(8);
    }
    if (more) y += dp(6) + dp(28) + dp(14);
    SendMessageW(btn[3], WM_SETFONT, (WPARAM)font, FALSE);
    MoveWindow(bar, m, y, w, dp(6), TRUE);
    y += dp(18);
    for (int i = 0, x = dp(560) - m; i < 3; i++) {             /* from the right: close, install, remove */
        HWND b = btn[2 - i == 0 ? 1 : 2 - i == 1 ? 0 : 2];
        const int bw = dp(b == btn[1] ? 130 : 120);
        x -= bw;
        SendMessageW(b, WM_SETFONT, (WPARAM)font, FALSE);
        MoveWindow(b, x, y, bw, dp(30), TRUE);
        x -= dp(8);
    }
    MoveWindow(btn[3], m, y, dp(118), dp(30), TRUE);
    y += dp(30) + dp(20);
    RECT r = { 0, 0, dp(560), y };
    AdjustWindowRectExForDpi(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE, 0, GetDpiForWindow(win));
    SetWindowPos(win, NULL, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER);
    InvalidateRect(win, NULL, TRUE);
}
static void refresh(void)
{
    WCHAR s[600];
    const BOOL can_test = pc.gpu && !pc.kernel && !pc.testsigning && !pc.secureboot, can_d3d = pc.gpu && !pc.kernel && (pc.testsigning || can_test);
    if (!pc.gpu)
        wcscpy(s, T("Nie znaleziono karty VideoCore VII. Ten instalator działa na Raspberry Pi 5 z Windows 11 i oprogramowaniem układowym RasPutWin, które udostępnia tę kartę. Na tym komputerze nie ma czego instalować.",
                    "The VideoCore VII GPU was not found. This installer is for a Raspberry Pi 5 running Windows 11 with the RasPutWin firmware, which exposes that GPU. There is nothing to install on this computer."));
    else if (pc.kernel)
        swprintf(s, 600, T("Wykryto kartę VideoCore VII i sterownik RasPutWin %ls.", "Found the VideoCore VII GPU and the RasPutWin driver %ls."), pc.version);
    else if (can_d3d)
        wcscpy(s, T("Wykryto kartę VideoCore VII, ale nie ma sterownika RasPutWin. Vulkan i OpenGL korzystają z jego części systemowej, więc zaznacz też trzecią opcję.",
                    "Found the VideoCore VII GPU, but the RasPutWin driver is missing. Vulkan and OpenGL rely on its kernel part, so select the third option too."));
    else
        wcscpy(s, T("Wykryto kartę VideoCore VII, ale nie ma sterownika RasPutWin, a Secure Boot nie pozwala włączyć trybu testowego, którego ten sterownik wymaga. Secure Boot wyłącza się w ustawieniach UEFI, instalator tego nie robi.",
                    "Found the VideoCore VII GPU, but the RasPutWin driver is missing and Secure Boot blocks the Windows test mode that driver needs. Secure Boot is turned off in the UEFI settings; the installer does not do that."));
    SetWindowTextW(text[STATE], s);
    if (pc.kernel) swprintf(s, 600, T("Już zainstalowany w wersji %ls. Instalator go nie zmieni.", "Already installed, version %ls. The installer will not change it."), pc.version);
    else wcscpy(s, T("Tylko dla komputerów, na których go brakuje. Oryginalne pliki RasPutWin 0.4.5.0, ze sterownikiem jądra. Dodaje do zaufanych certyfikat projektu RasPutWin.",
                     "Only for computers that lack it. Original RasPutWin 0.4.5.0 files, including a kernel driver. Trusts the RasPutWin project's certificate."));
    SetWindowTextW(text[NOTE_D3D], s);
    SetWindowTextW(text[NOTE_TEST], pc.testsigning ? T("Już włączony.", "Already on.") :
        pc.secureboot ? T("Niedostępny, bo działa Secure Boot.", "Not available while Secure Boot is on.") :
        T("Potrzebny sterownikowi RasPutWin. Windows wczytuje wtedy także sterowniki jądra bez podpisu Microsoftu. Instalator zapyta przed zmianą.",
          "Needed by the RasPutWin driver. Windows then also loads kernel drivers that Microsoft has not signed. The installer asks before changing it."));
    EnableWindow(box[3], can_test && !busy);
    if (!can_test) SendMessageW(box[3], BM_SETCHECK, pc.testsigning ? BST_CHECKED : BST_UNCHECKED, 0);
    const BOOL usable = pc.gpu && (pc.kernel || can_d3d) && !busy;
    EnableWindow(box[4], usable); EnableWindow(box[5], usable);
    for (int i = 3; i < BTNS; i++) EnableWindow(btn[i], !busy);
    WCHAR log[MAX_PATH + 20];
    home(log); wcscat(log, L"\\install.log");
    EnableWindow(btn[6], GetFileAttributesW(log) != INVALID_FILE_ATTRIBUTES);
    EnableWindow(box[0], usable); EnableWindow(box[1], usable);
    EnableWindow(box[2], can_d3d && !busy);
    if (!usable && !busy) for (int i = 0; i < 2; i++) SendMessageW(box[i], BM_SETCHECK, BST_UNCHECKED, 0);
    EnableWindow(btn[0], usable);
    EnableWindow(btn[1], !busy);
    EnableWindow(btn[2], !busy);
    ShowWindow(btn[1], pc.apr ? SW_SHOW : SW_HIDE);
    ShowWindow(bar, busy ? SW_SHOW : SW_HIDE);
}
static DWORD WINAPI worker(void *unused)
{
    PostMessageW(win, WM_DONE, run_elevated(win, job), 0);
    return 0;
}
static void start(const WCHAR *args)
{
    wcscpy(job, args);
    busy = TRUE;
    refresh();
    CloseHandle(CreateThread(NULL, 0, worker, NULL, 0, NULL));
}
static BOOL checked(int i);
static void finished(HWND w, DWORD code)
{
    WCHAR dir[MAX_PATH], s[800];
    home(dir);
    if (code == ERROR_CANCELLED) return;
    if (!code && !removing && box[5] && checked(5)) {
        WCHAR sys[MAX_PATH], exe[MAX_PATH + 20];
        GetSystemDirectoryW(sys, MAX_PATH);
        swprintf(exe, MAX_PATH + 20, L"%ls\\shutdown.exe", sys);
        ShellExecuteW(w, NULL, exe, T("/r /t 30 /c \"Pi3D: Windows uruchomi się ponownie za 30 sekund. Zapisz swoją pracę.\"",
                                      "/r /t 30 /c \"Pi3D: Windows restarts in 30 seconds. Save your work.\""), NULL, SW_HIDE);
        if (MessageBoxW(w, T("Zainstalowano. Windows uruchomi się ponownie za 30 sekund. Zapisz swoją pracę.\n\nAnuluj zatrzymuje restart.", "Installed. Windows restarts in 30 seconds. Save your work.\n\nCancel stops the restart."),
                        L"Pi3D", MB_OKCANCEL | MB_ICONINFORMATION) == IDCANCEL) ShellExecuteW(w, NULL, exe, L"/a", NULL, SW_HIDE);
    } else if (!code)
        MessageBoxW(w, removing ? T("Usunięto. Uruchom ponownie Windows, aby dokończyć.", "Removed. Restart Windows to finish.")
                                : T("Zainstalowano. Uruchom ponownie Windows, aby programy zaczęły używać nowych sterowników.", "Installed. Restart Windows so that programs start using the new drivers."),
                    L"Pi3D", MB_ICONINFORMATION);
    else {
        swprintf(s, 800, T("Nie udało się (kod %lu). Szczegóły są w pliku:\n%ls\\install.log", "It did not work (code %lu). Details are in:\n%ls\\install.log"), code, dir);
        MessageBoxW(w, s, L"Pi3D", MB_ICONERROR);
    }
}
static BOOL ask_remove(HWND w)
{
    return MessageBoxW(w, T("Usunąć sterowniki Vulkan i OpenGL Pi3D oraz ich certyfikat?\n\nSterownik RasPutWin i Direct3D 11 zostaną.",
                            "Remove the Pi3D Vulkan and OpenGL drivers and their certificate?\n\nThe RasPutWin driver and Direct3D 11 stay."),
                       L"Pi3D", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES;
}
/* Every fixed text, so that the language can change while the window is open. */
static void set_texts(void)
{
    SetWindowTextW(win, pc.simulated ? T("Pi3D – instalator (symulacja)", "Pi3D Setup (simulation)") : T("Pi3D – instalator", "Pi3D Setup"));
    SetWindowTextW(text[TITLE], T("Pi3D: Vulkan i OpenGL dla Raspberry Pi 5", "Pi3D: Vulkan and OpenGL for Raspberry Pi 5"));
    SetWindowTextW(text[NOTE_VK], T("Dla programów ARM64 i x64.", "For ARM64 and x64 programs."));
    SetWindowTextW(text[NOTE_GL], T("Dla programów ARM64. Programy x64 dalej używają OpenGL z Windows.", "For ARM64 programs. x64 programs keep using the OpenGL that comes with Windows."));
    SetWindowTextW(text[INFO], T("Sterowniki są eksperymentalne. Instalacja:\n•  tworzy na tym komputerze certyfikat, dodaje go do zaufanych i od razu kasuje jego klucz prywatny,\n•  dodaje pakiety do sterowników Windows,\n•  nie zmienia zainstalowanego sterownika RasPutWin,\n•  wymaga ponownego uruchomienia Windows.",
                                 "These drivers are experimental. Installing:\n•  makes a certificate on this computer, trusts it and deletes its private key right away,\n•  adds the packages to the Windows drivers,\n•  does not change an installed RasPutWin driver,\n•  needs a restart of Windows."));
    SetWindowTextW(text[NOTE_POINT], T("Pozwala cofnąć zmiany w Windows. Działa, gdy ochrona systemu jest włączona.", "Lets you undo the changes in Windows. Works if system protection is on."));
    SetWindowTextW(box[3], T("Włącz tryb testowy Windows", "Turn on Windows test mode"));
    SetWindowTextW(box[4], T("Utwórz punkt przywracania przed instalacją", "Create a restore point before installing"));
    SetWindowTextW(box[5], T("Uruchom ponownie Windows zaraz po instalacji", "Restart Windows right after installing"));
    const WCHAR *bn[BTNS] = { T("Zainstaluj", "Install"), T("Odinstaluj Pi3D", "Uninstall Pi3D"), T("Zamknij", "Close"), more ? T("Zaawansowane ▴", "Advanced ▴") : T("Zaawansowane ▾", "Advanced ▾"),
        T("Pokaż plan", "Show the plan"), T("Wypakuj pliki…", "Extract files…"), T("Dziennik", "Log"), T("English", "Polski") };
    for (int i = 0; i < BTNS; i++) SetWindowTextW(btn[i], bn[i]);
    refresh(); layout();
}
static BOOL checked(int i) { return SendMessageW(box[i], BM_GETCHECK, 0, 0) == BST_CHECKED; }

/* Runs the script with -Check, which changes nothing, and shows what it printed. */
static void show_plan(HWND w)
{
    WCHAR tmp[MAX_PATH], dir[MAX_PATH], out[MAX_PATH + 20], args[160] = L" -Check", more_args[128], s[3000] = L"";
    const BOOL d = checked(2) && !pc.kernel;
    GetTempPathW(MAX_PATH, tmp);
    swprintf(dir, MAX_PATH, L"%lsPi3DSetup-plan-%lu", tmp, GetCurrentProcessId());
    swprintf(out, MAX_PATH + 20, L"%ls\\plan.txt", dir);
    CreateDirectoryW(dir, NULL);
    SetCursor(LoadCursorW(NULL, (const WCHAR *)IDC_WAIT));
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    HANDLE f = CreateFileW(out, GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, 0, NULL);
    if (f != INVALID_HANDLE_VALUE && unpack(dir)) {
        script_args((checked(0) ? VK : 0) | (checked(1) ? GL : 0) | (d ? D3D : 0) | (d && !pc.testsigning ? TEST : 0) | (checked(4) ? RESTORE : 0), more_args);
        wcscat(args, more_args);
        HANDLE o = GetStdHandle(STD_OUTPUT_HANDLE), e = GetStdHandle(STD_ERROR_HANDLE);
        SetStdHandle(STD_OUTPUT_HANDLE, f); SetStdHandle(STD_ERROR_HANDLE, f);
        run_script(dir, args, TRUE);
        SetStdHandle(STD_OUTPUT_HANDLE, o); SetStdHandle(STD_ERROR_HANDLE, e);
        char b[2800];
        DWORD n = 0;
        HANDLE r = CreateFileW(out, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (r != INVALID_HANDLE_VALUE) { ReadFile(r, b, sizeof(b) - 1, &n, NULL); CloseHandle(r); }
        b[n] = 0;
        MultiByteToWideChar(CP_OEMCP, 0, b, -1, s, 3000);
    }
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    wipe(dir);
    MessageBoxW(w, s[0] ? s : T("Plik instalatora jest uszkodzony.", "The installer file is damaged."), T("Plan – nic nie zostało zmienione", "Plan – nothing was changed"), s[0] ? MB_ICONINFORMATION : MB_ICONERROR);
}
static void extract(HWND w)
{
    WCHAR dir[MAX_PATH], to[MAX_PATH * 2];
    PIDLIST_ABSOLUTE id = SHBrowseForFolderW(&(BROWSEINFOW){ .hwndOwner = w, .ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE,
        .lpszTitle = T("Wybierz folder. Pliki trafią do podfolderu „Pi3D pliki”.", "Choose a folder. The files go to a subfolder named \"Pi3D files\".") });
    if (!id) return;
    const BOOL ok = SHGetPathFromIDListW(id, dir);
    CoTaskMemFree(id);
    if (!ok) return;
    swprintf(to, MAX_PATH * 2, L"%ls\\%ls", dir, T("Pi3D pliki", "Pi3D files"));
    /* An existing folder may hold something of the user's. */
    if (!CreateDirectoryW(to, NULL)) { MessageBoxW(w, T("Nie można utworzyć folderu. Może już istnieje?", "Cannot create the folder. Does it exist already?"), L"Pi3D", MB_ICONERROR); return; }
    if (unpack(to)) ShellExecuteW(w, L"open", to, NULL, NULL, SW_SHOWNORMAL);
    else MessageBoxW(w, T("Nie udało się wypakować plików.", "Could not extract the files."), L"Pi3D", MB_ICONERROR);
}
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM l)
{
    switch (m) {
    case WM_CREATE: {
        win = w;
        HINSTANCE in = GetModuleHandleW(NULL);
        for (int i = 0; i < TEXTS; i++) text[i] = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_NOPREFIX, 0, 0, 0, 0, w, NULL, in, NULL);
        static const WCHAR *name[BOXES] = { L"Vulkan", L"OpenGL 3.3", L"Direct3D 11 (RasPutWin 0.4.5.0)", L"", L"", L"" };
        for (int i = 0; i < BOXES; i++)
            box[i] = CreateWindowExW(0, L"BUTTON", name[i], WS_CHILD | (i < 3 ? WS_VISIBLE : 0) | WS_TABSTOP | BS_AUTOCHECKBOX, 0, 0, 0, 0, w, (HMENU)(INT_PTR)(ID_VK + i), in, NULL);
        SendMessageW(box[0], BM_SETCHECK, BST_CHECKED, 0); SendMessageW(box[1], BM_SETCHECK, BST_CHECKED, 0);
        static const int order[BTNS] = { 4, 5, 6, 7, 3, 1, 0, 2 };                  /* tab order, from top left */
        for (int k = 0; k < BTNS; k++) {
            const int i = order[k];
            btn[i] = CreateWindowExW(0, L"BUTTON", L"", WS_CHILD | (i < TOOL ? WS_VISIBLE : 0) | WS_TABSTOP | (i ? 0 : BS_DEFPUSHBUTTON), 0, 0, 0, 0, w, (HMENU)(INT_PTR)(ID_INSTALL + i), in, NULL);
        }
        SendMessageW(btn[0], BCM_SETSHIELD, 0, TRUE); SendMessageW(btn[1], BCM_SETSHIELD, 0, TRUE);
        bar = CreateWindowExW(0, PROGRESS_CLASSW, NULL, WS_CHILD | PBS_MARQUEE, 0, 0, 0, 0, w, NULL, in, NULL);
        SendMessageW(bar, PBM_SETMARQUEE, TRUE, 30);
        set_texts();
        return 0;
    }
    case WM_DPICHANGED: {
        const RECT *r = (const RECT *)l;
        SetWindowPos(w, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        layout();
        return 0;
    }
    case WM_CTLCOLORSTATIC:
        SetBkColor((HDC)a, GetSysColor(COLOR_WINDOW)); SetTextColor((HDC)a, GetSysColor(COLOR_WINDOWTEXT));
        return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    case WM_COMMAND:
        if (LOWORD(a) == ID_CLOSE || LOWORD(a) == IDCANCEL) SendMessageW(w, WM_CLOSE, 0, 0);
        if (LOWORD(a) == ID_INSTALL && !busy) {
            WCHAR s[32];
            const BOOL d = checked(2) && !pc.kernel;
            if (!checked(0) && !checked(1) && !d) { MessageBoxW(w, T("Zaznacz, co zainstalować.", "Select what to install."), L"Pi3D", MB_ICONINFORMATION); return 0; }
            if (!pc.kernel && !d) {
                MessageBoxW(w, T("Vulkan i OpenGL potrzebują sterownika RasPutWin, którego tu nie ma. Zaznacz też Direct3D 11 (RasPutWin) albo zainstaluj RasPutWin osobno.",
                                 "Vulkan and OpenGL need the RasPutWin driver, which is missing here. Select Direct3D 11 (RasPutWin) too, or install RasPutWin separately."), L"Pi3D", MB_ICONINFORMATION);
                return 0;
            }
            BOOL test = FALSE;
            if (d && !pc.testsigning) {
                if (MessageBoxW(w, T("Sterownik RasPutWin działa tylko w trybie testowym Windows. Włączyć ten tryb?\n\n"
                                     "Co to zmienia: Windows będzie wczytywać sterowniki jądra, których Microsoft nie podpisał. To słabsza ochrona przed złośliwymi sterownikami. Na pulpicie pojawi się napis „Tryb testowy”.\n\n"
                                     "Jeśli dysk jest zaszyfrowany (BitLocker), przygotuj klucz odzyskiwania, bo Windows może o niego poprosić po restarcie.\n\n"
                                     "Odinstalowanie Pi3D nie wyłączy trybu testowego, bo RasPutWin dalej go potrzebuje.",
                                     "The RasPutWin driver only works in Windows test mode. Turn it on?\n\n"
                                     "What changes: Windows will load kernel drivers that Microsoft has not signed, which is weaker protection against malicious drivers. The desktop shows \"Test Mode\".\n\n"
                                     "If the disk is encrypted (BitLocker), have the recovery key ready, because Windows may ask for it after the restart.\n\n"
                                     "Uninstalling Pi3D does not turn test mode off, because RasPutWin still needs it."),
                                L"Pi3D", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return 0;
                test = TRUE;
            }
            if (pc.simulated) { MessageBoxW(w, T("To tylko symulacja, nic nie zainstalowano.", "This is a simulation, nothing was installed."), L"Pi3D", MB_ICONINFORMATION); return 0; }
            removing = FALSE;
            swprintf(s, 32, L"/apply %ls%ls%ls%ls%ls", checked(0) ? L"v" : L"", checked(1) ? L"g" : L"", d ? L"d" : L"", test ? L"t" : L"", checked(4) ? L"p" : L"");
            start(s);
        }
        if (LOWORD(a) == ID_MORE) { more = !more; set_texts(); }
        if (LOWORD(a) == ID_LANG) { pl = !pl; set_texts(); }
        if (LOWORD(a) == ID_TEST && checked(3)) SendMessageW(box[2], BM_SETCHECK, BST_CHECKED, 0);      /* only the driver needs it */
        if (LOWORD(a) == ID_D3D && !pc.testsigning) SendMessageW(box[3], BM_SETCHECK, checked(2) ? BST_CHECKED : BST_UNCHECKED, 0);
        if (LOWORD(a) == ID_TEST && !checked(3)) SendMessageW(box[2], BM_SETCHECK, BST_UNCHECKED, 0);
        if (LOWORD(a) == ID_PLAN) show_plan(w);
        if (LOWORD(a) == ID_EXTRACT) extract(w);
        if (LOWORD(a) == ID_LOG) { WCHAR s[MAX_PATH + 20]; home(s); wcscat(s, L"\\install.log"); ShellExecuteW(w, L"open", L"notepad.exe", s, NULL, SW_SHOWNORMAL); }
        if (LOWORD(a) == ID_REMOVE && !busy && ask_remove(w)) { removing = TRUE; start(L"/remove"); }
        return 0;
    case WM_DONE:
        busy = FALSE;
        detect(NULL); refresh(); layout();
        finished(w, (DWORD)a);
        return 0;
    case WM_CLOSE:
        if (!busy) DestroyWindow(w);
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(w, m, a, l);
}

static void print(const char *s)
{
    DWORD n;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, (DWORD)strlen(s), &n, NULL);
}

int WINAPI wWinMain(HINSTANCE in, HINSTANCE prev, PWSTR line, int show)
{
    int argc;
    WCHAR **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    const WCHAR *cmd = argc > 1 ? argv[1] : L"", *arg = argc > 2 ? argv[2] : NULL;
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);

    if (!wcscmp(cmd, L"/apply")) return apply(parts_of(arg));
    if (!wcscmp(cmd, L"/remove")) return remove_all();
    if (!wcscmp(cmd, L"/state") || !wcscmp(cmd, L"/check")) {
        char s[300];
        detect(NULL);
        snprintf(s, sizeof(s), "Pi3DSetup %s: gpu %d, rasputwin %d (%ls), test signing %d, secure boot %d, apr installed %d, elevated %d\r\n", APR_VERSION, pc.gpu, pc.kernel, pc.version, pc.testsigning, pc.secureboot, pc.apr, elevated());
        print(s);
        if (!wcscmp(cmd, L"/state")) return 0;
        WCHAR dir[MAX_PATH], tmp[MAX_PATH], args[128] = L" -Check", more[128];
        GetTempPathW(MAX_PATH, tmp);
        swprintf(dir, MAX_PATH, L"%lsPi3DSetup-check-%lu", tmp, GetCurrentProcessId());
        CreateDirectoryW(dir, NULL);
        DWORD code = 3;
        if (unpack(dir)) {
            if (arg && !wcscmp(arg, L"remove")) wcscpy(more, L" -Remove"); else script_args(parts_of(arg ? arg : L"vg"), more);
            wcscat(args, more);
            code = run_script(dir, args, TRUE);
        } else print("the payload is damaged\r\n");
        wipe(dir);
        return code;
    }
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    InitCommonControlsEx(&(INITCOMMONCONTROLSEX){ sizeof(INITCOMMONCONTROLSEX), ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES });
    if (!wcscmp(cmd, L"/uninstall")) {
        if (!ask_remove(NULL)) return 0;
        removing = TRUE;
        const DWORD code = run_elevated(NULL, L"/remove");
        finished(NULL, code);
        return code;
    }
    detect(!wcsncmp(cmd, L"/simulate:", 10) ? cmd + 10 : NULL);
    WNDCLASSEXW wc = { .cbSize = sizeof(wc), .lpfnWndProc = proc, .hInstance = in, .hCursor = LoadCursorW(NULL, (const WCHAR *)IDC_ARROW),
        .hbrBackground = (HBRUSH)(COLOR_WINDOW + 1), .lpszClassName = L"Pi3DSetup", .hIcon = LoadIconW(in, MAKEINTRESOURCEW(1)) };
    if (!wc.hIcon) wc.hIcon = LoadIconW(NULL, (const WCHAR *)IDI_APPLICATION);
    RegisterClassExW(&wc);
    HWND w = CreateWindowExW(WS_EX_CONTROLPARENT, L"Pi3DSetup", pc.simulated ? T("Pi3D – instalator (symulacja)", "Pi3D Setup (simulation)") : T("Pi3D – instalator", "Pi3D Setup"),
                             WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, CW_USEDEFAULT, CW_USEDEFAULT, 600, 560, NULL, NULL, in, NULL);
    ShowWindow(w, SW_SHOWNORMAL);
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) if (!IsDialogMessageW(w, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    return 0;
}
