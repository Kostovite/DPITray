// DpiTray - tray front end for GoodbyeDPI. Pure Win32 C, no CRT.
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0601    // Windows 7: newer APIs must be looked up at run time
#define WINVER 0x0601
#define INITGUID
#include <windows.h>
#include <shellapi.h>
#include <commdlg.h>
#include <commctrl.h>
#include <tlhelp32.h>
#include <winsvc.h>
#include <evntrace.h>
#include <evntcons.h>
#include <immintrin.h>
#include <intrin.h>

#pragma function(memset, memcpy)
void *memset(void *d, int c, size_t n) { __stosb((unsigned char *)d, (unsigned char)c, n); return d; }
void *memcpy(void *d, const void *s, size_t n) { __movsb((unsigned char *)d, (const unsigned char *)s, n); return d; }

#ifdef TEST_BUILD
#define APP L"DpiTrayTest"
#else
#define APP L"DpiTray"
#endif
#define HOSTLEN 254
#define MAXG 64
#define RECENT 200
#define MAXACT 4000
#define STATE_BYTES (1 << 20)

enum { WM_TRAY = WM_APP + 1, WM_DNS, WM_EXITED, WM_SHOWUI, WM_FETCHED };
enum { T_APPLY = 1, T_PUBLISH };
enum { A_TOGGLE = 1, A_GROUP, A_HOST, A_CLIP, A_ADDRECENT, A_MANAGE, A_CONNECT, A_BOOT, A_CONFIG, A_ICON, A_NOICON, A_CLASSIC, A_EXIT };
typedef struct { WCHAR name[HOSTLEN]; BOOL on; } Host;
typedef struct { WCHAR name[64]; BOOL on; int n, cap; Host *h; } Group;
typedef struct { WCHAR host[HOSTLEN]; WCHAR proc[64]; int count; } Recent;
typedef struct { DWORD pid; WCHAR host[HOSTLEN]; } DnsMsg;
typedef struct { BYTE type; short g, i; } Action;

static Group G[MAXG]; static int nG;
static Recent R[RECENT]; static int nR;          // newest first
static Action Act[MAXACT]; static int nAct;
static WCHAR Dir[MAX_PATH], CfgPath[MAX_PATH], HostsPath[MAX_PATH], ExeRel[MAX_PATH], IconRel[MAX_PATH], Args[512];
static BOOL Connect = FALSE, Boot, Paused, PublishPending;
static HWND Main, Ui;                             // Ui = classic window
static HANDLE Manager; static DWORD ManagerPid;
static HANDLE Fetching, FetchWait;
static LONG *State;                              // shared memory read by the manager window
static HANDLE Child, Wait; static DWORD Generation; static ULONGLONG StartedAt, RunHash;
static HICON IcoOn, IcoOff;
static UINT TaskbarMsg;
static TRACEHANDLE Session, Consumer; static HANDLE EtwThread;

static void Refresh(void);
static void Publish(void);
static void FillUi(void);
static void FillRecent(void);
static void ShowClassic(void);
static BOOL HasAvx2;
static void Apply(void);
static BOOL Start(void);
static void Stop(BOOL unload);

/* ------------------------------------------------------------------ text */

// AVX2: find the next '\n' (16 UTF-16 units per step). Buffer is padded by 32 bytes.
static BOOL DetectAvx2(void) {
    int r[4];
    __cpuid(r, 0);
    if (r[0] < 7) return FALSE;
    __cpuid(r, 1);
    if ((r[2] & (3 << 27)) != (3 << 27) || (_xgetbv(0) & 6) != 6) return FALSE;   // OSXSAVE, AVX, YMM enabled
    __cpuidex(r, 7, 0);
    return (r[1] >> 5) & 1;
}

static const WCHAR *FindEol(const WCHAR *p, const WCHAR *end) {
    if (!HasAvx2) { while (p < end && *p != '\n') p++; return p; }
    const __m256i nl = _mm256_set1_epi16('\n');
    while (p < end) {
        unsigned m = (unsigned)_mm256_movemask_epi8(_mm256_cmpeq_epi16(_mm256_loadu_si256((const __m256i *)p), nl));
        if (m) { unsigned long bit; _BitScanForward(&bit, m); _mm256_zeroupper(); p += bit / 2; return p < end ? p : end; }
        p += 16;
    }
    _mm256_zeroupper();
    return end;
}

// "https://www.Example.com:443/path" -> "example.com". FALSE if not a hostname.
static BOOL Normalize(const WCHAR *s, int len, WCHAR *out, BOOL stripWww) {
    const WCHAR *e = s + len, *p;
    while (s < e && *s <= ' ') s++;
    while (e > s && e[-1] <= ' ') e--;
    for (p = s; p + 2 < e; p++) if (p[0] == ':' && p[1] == '/' && p[2] == '/') { s = p + 3; break; }
    for (p = s; p < e; p++) if (*p == '/' || *p == '?' || *p == '#') { e = p; break; }
    for (p = s; p < e; p++) if (*p == '@') s = p + 1;
    for (p = s; p < e; p++) if (*p == ':') { e = p; break; }
    if (e - s > 2 && s[0] == '*' && s[1] == '.') s += 2;
    while (e > s && e[-1] == '.') e--;
    if (stripWww && e - s > 6 && (s[0] | 32) == 'w' && (s[1] | 32) == 'w' && (s[2] | 32) == 'w' && s[3] == '.') s += 4;
    int n = (int)(e - s), dots = 0, letters = 0;
    if (n < 4 || n >= HOSTLEN) return FALSE;
    for (int i = 0; i < n; i++) {
        WCHAR c = s[i];
        if (c >= 'A' && c <= 'Z') c += 32;
        if (c == '.') dots++;
        else if (c >= 'a' && c <= 'z') letters++;
        else if (!((c >= '0' && c <= '9') || c == '-' || c == '_')) return FALSE;
        out[i] = c;
    }
    out[n] = 0;
    return dots && letters && out[0] != '.' && out[0] != '-';
}

// Registrable domain: last two labels, or three for things like example.com.vn
static const WCHAR *BaseDomain(const WCHAR *h) {
    const WCHAR *dot[3] = {0}; int nd = 0, len = lstrlenW(h);
    for (int i = len - 1; i >= 0 && nd < 3; i--) if (h[i] == '.') dot[nd++] = h + i;
    if (nd < 2) return h;
    static const WCHAR *const second[] = { L"com", L"co", L"net", L"org", L"edu", L"gov", L"ac" };
    if (h + len - dot[0] == 3) {
        int l = (int)(dot[0] - dot[1] - 1);
        for (int i = 0; i < ARRAYSIZE(second); i++)
            if (lstrlenW(second[i]) == l && CompareStringOrdinal(dot[1] + 1, l, second[i], l, TRUE) == CSTR_EQUAL)
                return nd == 3 ? dot[2] + 1 : h;
    }
    return dot[1] + 1;
}

/* ------------------------------------------------------------------ model */

static int AddGroup(const WCHAR *name, BOOL on) {
    for (int i = 0; i < nG; i++) if (!lstrcmpiW(G[i].name, name)) return i;
    if (nG == MAXG) return -1;
    memset(&G[nG], 0, sizeof(Group));
    lstrcpynW(G[nG].name, name, 64); G[nG].on = on;
    return nG++;
}

static BOOL AddHost(int g, const WCHAR *name, BOOL on) {
    if (g < 0 || g >= nG) return FALSE;
    Group *p = &G[g];
    for (int i = 0; i < p->n; i++) if (!lstrcmpW(p->h[i].name, name)) { p->h[i].on = on; return TRUE; }
    if (p->n == p->cap) {
        int cap = p->cap ? p->cap * 2 : 16;
        Host *h = p->h ? HeapReAlloc(GetProcessHeap(), 0, p->h, cap * sizeof(Host))
                       : HeapAlloc(GetProcessHeap(), 0, cap * sizeof(Host));
        if (!h) return FALSE;
        p->h = h; p->cap = cap;
    }
    lstrcpynW(p->h[p->n].name, name, HOSTLEN); p->h[p->n++].on = on;
    return TRUE;
}

static void DelHost(int g, int i) {
    Group *p = &G[g];
    for (; i < p->n - 1; i++) p->h[i] = p->h[i + 1];
    p->n--;
}

static void DelGroup(int g) {
    if (G[g].h) HeapFree(GetProcessHeap(), 0, G[g].h);
    for (; g < nG - 1; g++) G[g] = G[g + 1];
    nG--;
}

// Is host (or a parent domain) already listed?
static BOOL Listed(const WCHAR *host) {
    for (int g = 0; g < nG; g++)
        for (int i = 0; i < G[g].n; i++) {
            const WCHAR *s = host, *x = G[g].h[i].name;
            for (;;) {
                if (!lstrcmpW(s, x)) return TRUE;
                while (*s && *s != '.') s++;
                if (!*s) break;
                s++;
            }
        }
    return FALSE;
}

/* ------------------------------------------------------------------ files */

static BOOL WriteUtf8(const WCHAR *path, const WCHAR *text, int len) {
    int n = WideCharToMultiByte(CP_UTF8, 0, text, len, 0, 0, 0, 0);
    char *u = HeapAlloc(GetProcessHeap(), 0, n + 1);
    if (!u) return FALSE;
    WideCharToMultiByte(CP_UTF8, 0, text, len, u, n, 0, 0);
    WCHAR tmp[MAX_PATH + 8]; wsprintfW(tmp, L"%s.tmp", path);
    HANDLE f = CreateFileW(tmp, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    BOOL ok = f != INVALID_HANDLE_VALUE;
    if (ok) {
        DWORD w; ok = WriteFile(f, u, n, &w, 0) && w == (DWORD)n;
        CloseHandle(f);
        if (ok) ok = MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING);
    }
    HeapFree(GetProcessHeap(), 0, u);
    return ok;
}

typedef struct { WCHAR *p; int n, cap; } Str;
static void Put(Str *s, const WCHAR *a) {
    int l = lstrlenW(a);
    if (s->n + l + 1 > s->cap) {
        int cap = (s->n + l + 1) * 2 + 4096;
        WCHAR *p = s->p ? HeapReAlloc(GetProcessHeap(), 0, s->p, cap * 2) : HeapAlloc(GetProcessHeap(), 0, cap * 2);
        if (!p) return;
        s->p = p; s->cap = cap;
    }
    memcpy(s->p + s->n, a, l * 2); s->n += l;
}

static void SaveConfig(void) {
    Str s = {0};
    Put(&s, L"# DpiTray config. [+Group] is on, [-Group] is off, -host is a disabled host.\r\n");
    Put(&s, L"exe="); Put(&s, ExeRel);
    Put(&s, L"\r\nargs="); Put(&s, Args);
    Put(&s, L"\r\nicon="); Put(&s, IconRel);
    Put(&s, Connect ? L"\r\nconnect=1\r\n" : L"\r\nconnect=0\r\n");
    for (int g = 0; g < nG; g++) {
        Put(&s, G[g].on ? L"\r\n[+" : L"\r\n[-"); Put(&s, G[g].name); Put(&s, L"]\r\n");
        for (int i = 0; i < G[g].n; i++) {
            if (!G[g].h[i].on) Put(&s, L"-");
            Put(&s, G[g].h[i].name); Put(&s, L"\r\n");
        }
    }
    if (s.p) { WriteUtf8(CfgPath, s.p, s.n); HeapFree(GetProcessHeap(), 0, s.p); }
}

// Writes the blacklist GoodbyeDPI reads; returns a content hash, 0 if empty.
static ULONGLONG SaveHosts(void) {
    Str s = {0};
    ULONGLONG hash = 1469598103934665603ULL;
    for (int g = 0; g < nG; g++) if (G[g].on)
        for (int i = 0; i < G[g].n; i++) if (G[g].h[i].on) { Put(&s, G[g].h[i].name); Put(&s, L"\n"); }
    for (int i = 0; i < s.n; i++) hash = (hash ^ s.p[i]) * 1099511628211ULL;
    WriteUtf8(HostsPath, s.p ? s.p : L"", s.n);
    BOOL empty = !s.n;
    if (s.p) HeapFree(GetProcessHeap(), 0, s.p);
    return empty ? 0 : hash;
}

static WCHAR *ReadText(const WCHAR *path, int *len) {
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    if (f == INVALID_HANDLE_VALUE) return 0;
    DWORD n = GetFileSize(f, 0), got = 0;
    char *u = n < (16 << 20) ? HeapAlloc(GetProcessHeap(), 0, n + 1) : 0;
    if (u) ReadFile(f, u, n, &got, 0);
    CloseHandle(f);
    if (!u) return 0;
    int skip = got >= 3 && (BYTE)u[0] == 0xEF && (BYTE)u[1] == 0xBB && (BYTE)u[2] == 0xBF ? 3 : 0;
    int w = MultiByteToWideChar(CP_UTF8, 0, u + skip, got - skip, 0, 0);
    WCHAR *t = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, (w + 20) * 2);
    if (t) MultiByteToWideChar(CP_UTF8, 0, u + skip, got - skip, t, w);
    HeapFree(GetProcessHeap(), 0, u);
    *len = w;
    return t;
}

static BOOL Prefix(const WCHAR *line, int n, const WCHAR *key) {
    int k = lstrlenW(key);
    return n >= k && CompareStringOrdinal(line, k, key, k, FALSE) == CSTR_EQUAL;
}

static void LoadConfig(void) {
    lstrcpyW(ExeRel, L"goodbyedpi-0.2.3rc3-2\\x86_64\\goodbyedpi.exe");
    lstrcpyW(Args, L"-e 2 --native-frag");
    int len; WCHAR *t = ReadText(CfgPath, &len);
    if (!t) {   // first run: seed groups
        static const WCHAR *const steam[] = { L"steampowered.com", L"steamcommunity.com", L"steamstatic.com",
            L"steamcontent.com", L"steamserver.net" };
        int g = AddGroup(L"Steam", TRUE);
        for (int i = 0; i < ARRAYSIZE(steam); i++) AddHost(g, steam[i], TRUE);
        SaveConfig();
        return;
    }
    int cur = -1;
    for (const WCHAR *p = t, *end = t + len; p < end;) {
        const WCHAR *eol = FindEol(p, end);
        int n = (int)(eol - p);
        while (n && p[n - 1] <= ' ') n--;
        if (!n || *p == '#') {}
        else if (*p == '[' && n > 3 && p[n - 1] == ']') {
            WCHAR name[64]; lstrcpynW(name, p + 2, min(n - 2, 64));
            cur = AddGroup(name, p[1] != '-');
        }
        else if (Prefix(p, n, L"exe=")) lstrcpynW(ExeRel, p + 4, min(n - 3, MAX_PATH));
        else if (Prefix(p, n, L"icon=")) lstrcpynW(IconRel, p + 5, min(n - 4, MAX_PATH));
        else if (Prefix(p, n, L"args=")) lstrcpynW(Args, p + 5, min(n - 4, 512));
        else if (Prefix(p, n, L"connect=")) Connect = n > 8 && p[8] == '1';
        else {
            BOOL on = *p != '-';
            WCHAR h[HOSTLEN];
            if (Normalize(p + !on, n - !on, h, FALSE)) {
                if (cur < 0) cur = AddGroup(L"Default", TRUE);
                AddHost(cur, h, on);
            }
        }
        p = eol + 1;
    }
    HeapFree(GetProcessHeap(), 0, t);
}

/* ------------------------------------------------------------------ process */

static DWORD Run(WCHAR *cmd, DWORD timeout) {
    STARTUPINFOW si = { sizeof si }; PROCESS_INFORMATION pi; DWORD code = (DWORD)-1;
    if (!CreateProcessW(0, cmd, 0, 0, FALSE, CREATE_NO_WINDOW, 0, 0, &si, &pi)) return code;
    if (WaitForSingleObject(pi.hProcess, timeout) == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    return code;
}

// Handle to any running goodbyedpi.exe (e.g. one started by the old shortcut)
static HANDLE FindDpi(void) {
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0), h = 0;
    PROCESSENTRY32W e = { sizeof e };
    if (s == INVALID_HANDLE_VALUE) return 0;
    for (BOOL ok = Process32FirstW(s, &e); ok && !h; ok = Process32NextW(s, &e))
        if (!lstrcmpiW(e.szExeFile, L"goodbyedpi.exe"))
            h = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, e.th32ProcessID);
    CloseHandle(s);
    return h;
}

static void Balloon(const WCHAR *text) {
    NOTIFYICONDATAW n = { sizeof n };
    n.hWnd = Main; n.uID = 1; n.uFlags = NIF_INFO; n.dwInfoFlags = NIIF_INFO;
    lstrcpyW(n.szInfoTitle, APP); lstrcpynW(n.szInfo, text, 256);
    Shell_NotifyIconW(NIM_MODIFY, &n);
}

static void TrayIcon(DWORD op) {
    NOTIFYICONDATAW n = { sizeof n };
    n.hWnd = Main; n.uID = 1; n.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    n.uCallbackMessage = WM_TRAY; n.hIcon = Child ? IcoOn : IcoOff;
    int hosts = 0;
    for (int g = 0; g < nG; g++) if (G[g].on) for (int i = 0; i < G[g].n; i++) hosts += G[g].h[i].on;
    wsprintfW(n.szTip, L"GoodbyeDPI %s - %d hosts", Child ? L"ON" : L"OFF", hosts);
    Shell_NotifyIconW(op, &n);
}

static void CALLBACK OnExit(PVOID gen, BOOLEAN timedOut) {
    (void)timedOut;
    PostMessageW(Main, WM_EXITED, (WPARAM)gen, 0);
}

static void Watch(void) {
    RegisterWaitForSingleObject(&Wait, Child, OnExit, (PVOID)(ULONG_PTR)++Generation, INFINITE, WT_EXECUTEONLYONCE);
}

static void Release(void) {
    if (Wait) { UnregisterWaitEx(Wait, INVALID_HANDLE_VALUE); Wait = 0; }
    if (Child) { CloseHandle(Child); Child = 0; }
    Generation++;
}

static void UnloadDriver(void) {
    SC_HANDLE m = OpenSCManagerW(0, 0, SC_MANAGER_CONNECT);
    if (!m) return;
    static const WCHAR *const names[] = { L"WinDivert", L"WinDivert14" };
    for (int i = 0; i < 2; i++) {
        SC_HANDLE s = OpenServiceW(m, names[i], SERVICE_STOP);
        if (s) { SERVICE_STATUS st; ControlService(s, SERVICE_CONTROL_STOP, &st); CloseServiceHandle(s); }
    }
    CloseServiceHandle(m);
}

static void KillOthers(void) {
    HANDLE h;
    for (int i = 0; i < 8 && (h = FindDpi()) != 0; i++) {
        TerminateProcess(h, 0); WaitForSingleObject(h, 2000); CloseHandle(h);
    }
}

static void Stop(BOOL unload) {
    KillTimer(Main, T_APPLY);
    if (Child) { TerminateProcess(Child, 0); WaitForSingleObject(Child, 2000); }
    Release();
    KillOthers();
    if (unload) UnloadDriver();
    Refresh();
}

static void CALLBACK OnFetched(PVOID unused, BOOLEAN timedOut) {
    (void)unused; (void)timedOut;
    PostMessageW(Main, WM_FETCHED, 0, 0);
}

// goodbyedpi.exe is missing: run get-goodbyedpi.ps1 in the background.
static void Fetch(void) {
    static WCHAR ps[MAX_PATH * 2], script[MAX_PATH * 2], cmd[MAX_PATH * 4 + 128];
    if (Fetching) return;
    wsprintfW(script, L"%s\\get-goodbyedpi.ps1", Dir);
    if (GetFileAttributesW(script) == INVALID_FILE_ATTRIBUTES) { Balloon(L"goodbyedpi.exe not found. Check exe= in the config."); return; }
    UINT n = GetSystemDirectoryW(ps, MAX_PATH);       // full path: we run elevated
    lstrcpyW(ps + n, L"\\WindowsPowerShell\\v1.0\\powershell.exe");
    wsprintfW(cmd, L"\"%s\" -NoProfile -ExecutionPolicy Bypass -File \"%s\"", ps, script);
    STARTUPINFOW si = { sizeof si }; PROCESS_INFORMATION pi;
    if (!CreateProcessW(ps, cmd, 0, 0, FALSE, CREATE_NO_WINDOW, 0, Dir, &si, &pi)) { Balloon(L"Could not start the download."); return; }
    CloseHandle(pi.hThread);
    Fetching = pi.hProcess;
    RegisterWaitForSingleObject(&FetchWait, Fetching, OnFetched, 0, INFINITE, WT_EXECUTEONLYONCE);
    Balloon(L"GoodbyeDPI is missing - downloading it from GitHub...");
}

static void ExePath(WCHAR *exe) {
    if (ExeRel[0] && ExeRel[1] == ':') lstrcpyW(exe, ExeRel);
    else wsprintfW(exe, L"%s\\%s", Dir, ExeRel);
}

static void Fetched(void) {
    DWORD code = 1; WCHAR exe[MAX_PATH * 2];
    if (!Fetching) return;
    GetExitCodeProcess(Fetching, &code);
    UnregisterWait(FetchWait); CloseHandle(Fetching); Fetching = 0;
    ExePath(exe);
    if (code == 0 && GetFileAttributesW(exe) != INVALID_FILE_ATTRIBUTES) Start();
    else Balloon(L"Download failed. Run get-goodbyedpi.ps1 by hand to see why.");
}

static BOOL Start(void) {
    static WCHAR cmd[MAX_PATH * 3 + 600];
    WCHAR exe[MAX_PATH * 2], wd[MAX_PATH * 2];
    RunHash = SaveHosts();
    if (!RunHash) { Balloon(L"No hosts enabled - nothing to do."); return FALSE; }
    ExePath(exe);
    if (GetFileAttributesW(exe) == INVALID_FILE_ATTRIBUTES) { Fetch(); return FALSE; }

    Release(); KillOthers();
    lstrcpyW(wd, exe);
    for (int i = lstrlenW(wd) - 1; i > 0; i--) if (wd[i] == '\\') { wd[i] = 0; break; }
    wsprintfW(cmd, L"\"%s\" %s", exe, Args);   // wsprintf is capped at 1024 chars per call
    wsprintfW(cmd + lstrlenW(cmd), L" --blacklist \"%s\"", HostsPath);

    STARTUPINFOW si = { sizeof si }; PROCESS_INFORMATION pi;
    if (!CreateProcessW(exe, cmd, 0, 0, FALSE, CREATE_NO_WINDOW, 0, wd, &si, &pi)) {
        Balloon(L"Could not start goodbyedpi.exe"); Refresh(); return FALSE;
    }
    CloseHandle(pi.hThread);
    Paused = FALSE;
    Child = pi.hProcess; StartedAt = GetTickCount64();
    Watch(); Refresh();
    return TRUE;
}

// Persist and, if running and the effective list changed, restart (debounced).
static void Apply(void) {
    SaveConfig();
    ULONGLONG h = SaveHosts();
    if ((Child && h != RunHash) || (Paused && h)) SetTimer(Main, T_APPLY, 700, 0);
    Refresh();
}

/* ------------------------------------------------------------------ DNS watch (ETW) */

DEFINE_GUID(DnsClientProvider, 0x1C95126E, 0x7EEA, 0x49A9, 0xA3, 0xFE, 0xA3, 0x78, 0xB0, 0x3D, 0xDB, 0x4D);
#define SESSION L"DpiTrayDns"
static struct { EVENT_TRACE_PROPERTIES p; WCHAR name[64]; } Props;

static void InitProps(void) {
    memset(&Props, 0, sizeof Props);
    Props.p.Wnode.BufferSize = sizeof Props;
    Props.p.Wnode.Flags = WNODE_FLAG_TRACED_GUID;
    Props.p.LogFileMode = EVENT_TRACE_REAL_TIME_MODE;
    Props.p.FlushTimer = 1;
    Props.p.LoggerNameOffset = sizeof(EVENT_TRACE_PROPERTIES);
}

static BOOL EndsWith(const WCHAR *s, const WCHAR *tail) {
    int n = lstrlenW(s), t = lstrlenW(tail);
    return n >= t && !lstrcmpW(s + n - t, tail);
}

static void WINAPI OnEvent(PEVENT_RECORD e) {
    if (e->EventHeader.EventDescriptor.Id != 3006 || !IsEqualGUID(&e->EventHeader.ProviderId, &DnsClientProvider)) return;
    const WCHAR *q = e->UserData;
    int max = e->UserDataLength / 2, n = 0;
    while (n < max && q[n]) n++;
    DnsMsg *m = HeapAlloc(GetProcessHeap(), 0, sizeof *m);
    if (!m) return;
    m->pid = e->EventHeader.ProcessId;
    if (!Normalize(q, n, m->host, FALSE) || EndsWith(m->host, L".local") || EndsWith(m->host, L".arpa") || !PostMessageW(Main, WM_DNS, 0, (LPARAM)m))
        HeapFree(GetProcessHeap(), 0, m);
}

static DWORD WINAPI EtwRun(void *unused) {
    (void)unused;
    ProcessTrace(&Consumer, 1, 0, 0);
    return 0;
}

static void StopWatch(void) {
    InitProps();
    ControlTraceW(0, SESSION, &Props.p, EVENT_TRACE_CONTROL_STOP);
    if (EtwThread) { WaitForSingleObject(EtwThread, 2000); CloseHandle(EtwThread); CloseTrace(Consumer); EtwThread = 0; }
}

static BOOL StartWatch(void) {
    StopWatch();                                  // clear a session left by a crash
    InitProps();
    if (StartTraceW(&Session, SESSION, &Props.p) != ERROR_SUCCESS) return FALSE;
    if (EnableTraceEx2(Session, &DnsClientProvider, EVENT_CONTROL_CODE_ENABLE_PROVIDER, TRACE_LEVEL_INFORMATION, 0, 0, 0, 0))
        return FALSE;
    EVENT_TRACE_LOGFILEW lf; memset(&lf, 0, sizeof lf);
    lf.LoggerName = SESSION;
    lf.ProcessTraceMode = PROCESS_TRACE_MODE_REAL_TIME | PROCESS_TRACE_MODE_EVENT_RECORD;
    lf.EventRecordCallback = OnEvent;
    Consumer = OpenTraceW(&lf);
    if (Consumer == INVALID_PROCESSTRACE_HANDLE) return FALSE;
    EtwThread = CreateThread(0, 0, EtwRun, 0, 0, 0);
    return EtwThread != 0;
}

static void ProcName(DWORD pid, WCHAR *out) {
    WCHAR path[MAX_PATH]; DWORD n = MAX_PATH;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    lstrcpyW(out, L"?");
    if (!h) return;
    if (QueryFullProcessImageNameW(h, 0, path, &n)) {
        const WCHAR *b = path;
        for (const WCHAR *p = path; *p; p++) if (*p == '\\') b = p + 1;
        lstrcpynW(out, b, 64);
    }
    CloseHandle(h);
}

static void OnDns(DnsMsg *m) {
    Recent r; int i;
    for (i = 0; i < nR; i++) if (!lstrcmpW(R[i].host, m->host)) break;
    if (i < nR) { r = R[i]; r.count++; }
    else {
        lstrcpyW(r.host, m->host); r.count = 1;
        if (nR < RECENT) nR++;
        i = nR - 1;
    }
    ProcName(m->pid, r.proc);
    for (; i > 0; i--) R[i] = R[i - 1];
    R[0] = r;
    HeapFree(GetProcessHeap(), 0, m);
    if (!PublishPending) { PublishPending = TRUE; SetTimer(Main, T_PUBLISH, 500, 0); }
}

/* ------------------------------------------------------------------ autostart */

static BOOL BootEnabled(void) {
    WCHAR cmd[] = L"schtasks.exe /query /tn DpiTray";
    return Run(cmd, 5000) == 0;
}

static void XmlText(const WCHAR *in, WCHAR *out) {
    for (; *in; in++) {
        const WCHAR *e = *in == '&' ? L"&amp;" : *in == '<' ? L"&lt;" : *in == '>' ? L"&gt;" : 0;
        if (e) while (*e) *out++ = *e++; else *out++ = *in;
    }
    *out = 0;
}

// Task Scheduler is the only way to start an elevated app at logon without a UAC prompt.
// schtasks with an XML definition works from Windows 7 on.
static void SetBoot(BOOL on) {
    static WCHAR cmd[MAX_PATH * 3], xml[4096], exe[MAX_PATH], safe[MAX_PATH * 5], user[600], safeUser[1024], file[MAX_PATH + 16];
    BOOL ok = FALSE;
    UINT sys = GetSystemDirectoryW(exe, MAX_PATH);
    static WCHAR tool[MAX_PATH + 16];
    lstrcpyW(tool, exe); lstrcpyW(tool + sys, L"\\schtasks.exe");
    if (on) {
        GetModuleFileNameW(0, exe, MAX_PATH);
        DWORD n = GetEnvironmentVariableW(L"USERDOMAIN", user, 256);
        if (n) user[n++] = '\\';
        GetEnvironmentVariableW(L"USERNAME", user + n, 256);
        XmlText(exe, safe); XmlText(user, safeUser);
        lstrcpyW(xml, L"\xFEFF<?xml version=\"1.0\" encoding=\"UTF-16\"?>"
            L"<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\"><Triggers><LogonTrigger><UserId>");
        lstrcatW(xml, safeUser);
        lstrcatW(xml, L"</UserId></LogonTrigger></Triggers><Principals><Principal id=\"Author\"><UserId>");
        lstrcatW(xml, safeUser);
        lstrcatW(xml, L"</UserId><LogonType>InteractiveToken</LogonType><RunLevel>HighestAvailable</RunLevel></Principal></Principals>"
            L"<Settings><DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries><StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>"
            L"<ExecutionTimeLimit>PT0S</ExecutionTimeLimit></Settings><Actions Context=\"Author\"><Exec><Command>");
        lstrcatW(xml, safe);
        lstrcatW(xml, L"</Command></Exec></Actions></Task>");
        wsprintfW(file, L"%s\\DpiTray.task.xml", Dir);
        HANDLE f = CreateFileW(file, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
        if (f != INVALID_HANDLE_VALUE) {
            DWORD w; WriteFile(f, xml, lstrlenW(xml) * 2, &w, 0); CloseHandle(f);
            wsprintfW(cmd, L"\"%s\" /create /tn DpiTray /xml \"%s\" /f", tool, file);
            ok = Run(cmd, 20000) == 0;
            DeleteFileW(file);
        }
    } else {
        wsprintfW(cmd, L"\"%s\" /delete /tn DpiTray /f", tool);
        ok = Run(cmd, 20000) == 0;
    }
    if (!ok) Balloon(L"Could not change the startup task.");
}

/* ------------------------------------------------------------------ clipboard */

static void AddFromClipboard(int g) {
    int added = 0;
    if (!OpenClipboard(Main)) return;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    const WCHAR *t = h ? GlobalLock(h) : 0;
    if (t) {
        for (const WCHAR *p = t; *p;) {
            while (*p && (*p <= ' ' || *p == ',' || *p == ';')) p++;
            const WCHAR *s = p;
            while (*p > ' ' && *p != ',' && *p != ';') p++;
            WCHAR host[HOSTLEN];
            if (p > s && Normalize(s, (int)(p - s), host, TRUE)) added += AddHost(g, host, TRUE);
        }
        GlobalUnlock(h);
    }
    CloseClipboard();
    WCHAR msg[128]; wsprintfW(msg, added ? L"Added %d host(s) to %s" : L"No hostname in the clipboard", added, G[g].name);
    Balloon(msg);
    if (added) Apply();
}

/* ------------------------------------------------------------------ manager (WinUI) link */

// State is published as tab-separated lines; seq is odd while it is being written.
static void IconPath(WCHAR *out);

static void Publish(void) {
    PublishPending = FALSE;
    if (!State) return;
    Str s = {0};
    WCHAR line[HOSTLEN * 2 + 128];
    wsprintfW(line, L"S\t%d\t%d\n", Child != 0, EtwThread != 0); Put(&s, line);
    WCHAR icon[MAX_PATH * 2]; IconPath(icon);
    wsprintfW(line, L"I\t%.500s\n", icon); Put(&s, line);
    for (int g = 0; g < nG; g++) {
        wsprintfW(line, L"G\t%d\t%s\n", G[g].on, G[g].name); Put(&s, line);
        for (int i = 0; i < G[g].n; i++) { wsprintfW(line, L"H\t%d\t%s\n", G[g].h[i].on, G[g].h[i].name); Put(&s, line); }
    }
    for (int r = 0; r < nR; r++) {
        wsprintfW(line, L"R\t%d\t%d\t%s\t%s\t%s\n", R[r].count, Listed(R[r].host), R[r].host, R[r].proc, BaseDomain(R[r].host));
        Put(&s, line);
    }
    int max = (STATE_BYTES - 8) / 2, n = s.n < max ? s.n : max;
    InterlockedIncrement(&State[0]);
    State[1] = n;
    if (n) memcpy(State + 2, s.p, n * 2);
    InterlockedIncrement(&State[0]);
    if (s.p) HeapFree(GetProcessHeap(), 0, s.p);
}

static void Refresh(void) { TrayIcon(NIM_MODIFY); Publish(); FillUi(); }

static void Toggle(void) { Paused = FALSE; if (Child) Stop(TRUE); else Start(); }

static int FindGroup(const WCHAR *name) {
    for (int i = 0; i < nG; i++) if (!lstrcmpiW(G[i].name, name)) return i;
    return -1;
}
static int FindHost(int g, const WCHAR *name) {
    for (int i = 0; i < G[g].n; i++) if (!lstrcmpW(G[g].h[i].name, name)) return i;
    return -1;
}

static void CleanName(WCHAR *t) {
    for (; *t; t++) if (*t == '[' || *t == ']' || *t < ' ') *t = '_';
}

// A request from the manager window: "verb\targ\targ...". Returns FALSE if refused.
static BOOL Command(const WCHAR *text, int len) {
    static WCHAR buf[2048];
    WCHAR *f[4] = { buf, L"", L"", L"" };
    lstrcpynW(buf, text, min(len + 1, 2048));
    int nf = 1;
    for (WCHAR *p = buf; *p && nf < 4; p++) if (*p == '\t') { *p = 0; f[nf++] = p + 1; }

    if (!lstrcmpW(f[0], L"power")) { Toggle(); return TRUE; }
    if (!lstrcmpW(f[0], L"rclear")) { nR = 0; Publish(); return TRUE; }
    if (!lstrcmpW(f[0], L"gadd")) {
        CleanName(f[1]);
        if (!f[1][0] || AddGroup(f[1], TRUE) < 0) return FALSE;
        Apply(); return TRUE;
    }
    int g = FindGroup(f[1]);
    if (g < 0) return FALSE;
    if (!lstrcmpW(f[0], L"gdel")) DelGroup(g);
    else if (!lstrcmpW(f[0], L"gon")) G[g].on = f[2][0] == '1';
    else if (!lstrcmpW(f[0], L"gren")) {
        CleanName(f[2]);
        int other = FindGroup(f[2]);
        if (!f[2][0] || (other >= 0 && other != g)) return FALSE;
        lstrcpynW(G[g].name, f[2], 64);
    }
    else if (!lstrcmpW(f[0], L"hadd") || !lstrcmpW(f[0], L"radd")) {
        WCHAR h[HOSTLEN];
        if (!Normalize(f[2], lstrlenW(f[2]), h, f[0][0] == 'h')) return FALSE;
        AddHost(g, f[0][0] == 'r' && f[3][0] != '1' ? BaseDomain(h) : h, TRUE);
    }
    else {
        int i = FindHost(g, f[2]);
        if (i < 0) return FALSE;
        if (!lstrcmpW(f[0], L"hdel")) DelHost(g, i);
        else if (!lstrcmpW(f[0], L"hon")) G[g].h[i].on = f[3][0] == '1';
        else return FALSE;
    }
    Apply();
    return TRUE;
}

static BOOL CALLBACK ManagerWindow(HWND w, LPARAM msg) {
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid == ManagerPid && IsWindowVisible(w)) {
        if (msg == WM_CLOSE) PostMessageW(w, WM_CLOSE, 0, 0);
        else { if (IsIconic(w)) ShowWindow(w, SW_RESTORE); SetForegroundWindow(w); }
    }
    return TRUE;
}

static BOOL CanRunWinUi(void) {
    typedef LONG (WINAPI *GetVer)(OSVERSIONINFOW *);
    GetVer get = (GetVer)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    OSVERSIONINFOW v = { sizeof v };
    WCHAR exe[MAX_PATH * 2];
    wsprintfW(exe, L"%s\\manager\\DpiTray.Manager.exe", Dir);
    return get && !get(&v) && v.dwBuildNumber >= 17763 && GetFileAttributesW(exe) != INVALID_FILE_ATTRIBUTES;
}

static void ShowUi(void) {
    if (!CanRunWinUi()) { ShowClassic(); return; }
    if (Manager && WaitForSingleObject(Manager, 0) == WAIT_TIMEOUT) { EnumWindows(ManagerWindow, 0); return; }
    if (Manager) { CloseHandle(Manager); Manager = 0; }
    WCHAR exe[MAX_PATH * 2], cmd[MAX_PATH * 2 + 64];
    wsprintfW(exe, L"%s\\manager\\DpiTray.Manager.exe", Dir);
    wsprintfW(cmd, L"\"%s\" %s", exe, APP);
    Publish();
    STARTUPINFOW si = { sizeof si }; PROCESS_INFORMATION pi;
    if (!CreateProcessW(exe, cmd, 0, 0, FALSE, 0, 0, 0, &si, &pi)) { ShowClassic(); return; }
    CloseHandle(pi.hThread);
    Manager = pi.hProcess; ManagerPid = pi.dwProcessId;
    AllowSetForegroundWindow(ManagerPid);
}

#include "classic.c"

/* ------------------------------------------------------------------ tray menu */

static UINT_PTR Id(BYTE type, int g, int i) {
    if (nAct >= MAXACT) return 0;
    Act[nAct].type = type; Act[nAct].g = (short)g; Act[nAct].i = (short)i;
    return ++nAct;
}

static void ChooseIcon(void);
static BOOL LoadIcons(void);

static void Menu(void) {
    nAct = 0;
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, Id(A_TOGGLE, 0, 0), Child ? L"Turn OFF\t(middle-click)" : L"Turn ON\t(middle-click)");
    AppendMenuW(m, MF_SEPARATOR, 0, 0);

    HMENU groups = CreatePopupMenu();
    for (int g = 0; g < nG; g++) {
        HMENU s = CreatePopupMenu();
        AppendMenuW(s, MF_STRING | (G[g].on ? MF_CHECKED : 0), Id(A_GROUP, g, 0), L"Group enabled");
        AppendMenuW(s, MF_SEPARATOR, 0, 0);
        for (int i = 0; i < G[g].n && i < 30; i++)
            AppendMenuW(s, MF_STRING | (G[g].h[i].on ? MF_CHECKED : 0), Id(A_HOST, g, i), G[g].h[i].name);
        if (G[g].n > 30) AppendMenuW(s, MF_STRING, Id(A_MANAGE, g, 0), L"More...");
        AppendMenuW(groups, MF_POPUP | (G[g].on ? MF_CHECKED : 0), (UINT_PTR)s, G[g].name);
    }
    AppendMenuW(m, MF_POPUP, (UINT_PTR)groups, L"Groups");

    HMENU clip = CreatePopupMenu(), rec = CreatePopupMenu();
    for (int g = 0; g < nG; g++) AppendMenuW(clip, MF_STRING, Id(A_CLIP, g, 0), G[g].name);
    AppendMenuW(m, MF_POPUP, (UINT_PTR)clip, L"Add clipboard to");
    int shown = 0;
    for (int r = 0; r < nR && shown < 15; r++) {
        if (Listed(R[r].host)) continue;
        HMENU s = CreatePopupMenu();
        WCHAR label[HOSTLEN + 80];
        for (int g = 0; g < nG; g++) {
            wsprintfW(label, L"Add %s to %s", BaseDomain(R[r].host), G[g].name);
            AppendMenuW(s, MF_STRING, Id(A_ADDRECENT, g, r), label);
        }
        wsprintfW(label, L"%s\t%s", R[r].host, R[r].proc);
        AppendMenuW(rec, MF_POPUP, (UINT_PTR)s, label);
        shown++;
    }
    if (!shown) AppendMenuW(rec, MF_GRAYED, 0, EtwThread ? L"Nothing new yet" : L"Monitor unavailable");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)rec, L"Add from recent connections");
    AppendMenuW(m, MF_STRING, Id(A_MANAGE, 0, 0), L"Manage lists...\t(click)");
    if (CanRunWinUi()) AppendMenuW(m, MF_STRING, Id(A_CLASSIC, 0, 0), L"Classic window");
    AppendMenuW(m, MF_SEPARATOR, 0, 0);
    AppendMenuW(m, MF_STRING | (Connect ? MF_CHECKED : 0), Id(A_CONNECT, 0, 0), L"Turn on when DpiTray opens");
    AppendMenuW(m, MF_STRING | (Boot ? MF_CHECKED : 0), Id(A_BOOT, 0, 0), L"Start with Windows");
    AppendMenuW(m, MF_STRING, Id(A_CONFIG, 0, 0), L"Open config file");
    AppendMenuW(m, MF_STRING, Id(A_ICON, 0, 0), L"Change icon...");
    if (IconRel[0]) AppendMenuW(m, MF_STRING, Id(A_NOICON, 0, 0), L"Default icon");
    AppendMenuW(m, MF_STRING, Id(A_EXIT, 0, 0), L"Exit (turns off)");

    // Snapshot the recent hosts: new DNS events can reorder R[] while the menu is open.
    static WCHAR snap[RECENT][HOSTLEN];
    for (int r = 0; r < nR; r++) lstrcpyW(snap[r], R[r].host);

    POINT pt; GetCursorPos(&pt);
    SetForegroundWindow(Main);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, Main, 0);
    DestroyMenu(m);
    if (cmd <= 0 || cmd > nAct) return;

    Action a = Act[cmd - 1];
    switch (a.type) {
    case A_TOGGLE: Toggle(); break;
    case A_GROUP: if (a.g < nG) { G[a.g].on = !G[a.g].on; Apply(); } break;
    case A_HOST: if (a.g < nG && a.i < G[a.g].n) { G[a.g].h[a.i].on = !G[a.g].h[a.i].on; Apply(); } break;
    case A_CLIP: if (a.g < nG) AddFromClipboard(a.g); break;
    case A_ADDRECENT: if (a.g < nG) { AddHost(a.g, BaseDomain(snap[a.i]), TRUE); Apply(); } break;
    case A_MANAGE: ShowUi(); break;
    case A_CLASSIC: ShowClassic(); break;
    case A_CONNECT: Connect = !Connect; SaveConfig(); break;
    case A_BOOT: SetBoot(!Boot); Boot = BootEnabled(); break;
    case A_CONFIG: {
        WCHAR p[MAX_PATH + 4]; wsprintfW(p, L"\"%s\"", CfgPath);
        ShellExecuteW(0, L"open", L"notepad.exe", p, 0, SW_SHOW);
        Balloon(L"Restart DpiTray after editing the file by hand.");
        break;
    }
    case A_ICON: ChooseIcon(); break;
    case A_NOICON: IconRel[0] = 0; LoadIcons(); SaveConfig(); Refresh(); break;
    case A_EXIT: DestroyWindow(Main); break;
    }
}

static LRESULT CALLBACK MainProc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    if (m == TaskbarMsg && m) { TrayIcon(NIM_ADD); return 0; }   // explorer restarted
    switch (m) {
    case WM_TRAY:
        if (lp == WM_LBUTTONUP) ShowUi();
        else if (lp == WM_MBUTTONUP) Toggle();
        else if (lp == WM_RBUTTONUP) Menu();
        return 0;
    case WM_SHOWUI: ShowUi(); return 0;
    case WM_DNS: OnDns((DnsMsg *)lp); return 0;
    case WM_FETCHED: Fetched(); return 0;
    case WM_COPYDATA: {
        const COPYDATASTRUCT *c = (const COPYDATASTRUCT *)lp;
        return c->dwData == 1 && c->lpData && Command(c->lpData, (int)(c->cbData / 2));
    }
    case WM_TIMER:
        KillTimer(w, wp);
        if (wp == T_APPLY) {
            if (Child && !SaveHosts()) { Stop(TRUE); Paused = TRUE; Balloon(L"Paused: no hosts enabled."); }
            else if (Child || (Paused && SaveHosts())) Start();
        }
        else if (wp == T_PUBLISH) { Publish(); FillRecent(); }
        return 0;
    case WM_EXITED:
        if ((DWORD)wp == Generation && Child) {
            DWORD code = 0; GetExitCodeProcess(Child, &code);
            Release(); Refresh();
            WCHAR msg[96]; wsprintfW(msg, L"GoodbyeDPI stopped (exit code %u)%s", code,
                GetTickCount64() - StartedAt < 3000 ? L". Check args= in the config." : L"");
            Balloon(msg);
        }
        return 0;
    case WM_ENDSESSION: if (wp) { Stop(TRUE); StopWatch(); } return 0;
    case WM_DESTROY: {
        if (Child) Stop(TRUE);
        if (Manager) EnumWindows(ManagerWindow, WM_CLOSE);
        NOTIFYICONDATAW n = { sizeof n }; n.hWnd = w; n.uID = 1;
        Shell_NotifyIconW(NIM_DELETE, &n);
        PostQuitMessage(0);
        return 0;
    }
    }
    return DefWindowProcW(w, m, wp, lp);
}

/* ------------------------------------------------------------------ icons */

// .ico through LoadImage; .png is valid icon resource data.
static HICON LoadIconFile(const WCHAR *path, int size) {
    HICON h = LoadImageW(0, path, IMAGE_ICON, size, size, LR_LOADFROMFILE);
    if (h) return h;
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    if (f == INVALID_HANDLE_VALUE) return 0;
    DWORD n = GetFileSize(f, 0), got = 0;
    BYTE *data = n && n < (4 << 20) ? HeapAlloc(GetProcessHeap(), 0, n) : 0;
    if (data && ReadFile(f, data, n, &got, 0) && got == n)
        h = CreateIconFromResourceEx(data, n, TRUE, 0x00030000, size, size, 0);
    if (data) HeapFree(GetProcessHeap(), 0, data);
    CloseHandle(f);
    return h;
}

// The "off" look of a custom icon: the same picture in grey.
static HICON Grey(HICON src, int size) {
    ICONINFO ii;
    if (!GetIconInfo(src, &ii)) return CopyIcon(src);
    HICON out = 0;
    DWORD *px = HeapAlloc(GetProcessHeap(), 0, size * size * 4);
    BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), size, -size, 1, 32, BI_RGB } };
    HDC dc = GetDC(0);
    if (px && ii.hbmColor && GetDIBits(dc, ii.hbmColor, 0, size, px, &bi, DIB_RGB_COLORS)) {
        for (int i = 0; i < size * size; i++) {
            DWORD c = px[i], y = (((c >> 16) & 255) * 77 + ((c >> 8) & 255) * 150 + (c & 255) * 29) >> 8;
            px[i] = (c & 0xFF000000) | y * 0x010101;
        }
        SetDIBits(dc, ii.hbmColor, 0, size, px, &bi, DIB_RGB_COLORS);
        out = CreateIconIndirect(&ii);
    }
    ReleaseDC(0, dc);
    if (px) HeapFree(GetProcessHeap(), 0, px);
    DeleteObject(ii.hbmColor); DeleteObject(ii.hbmMask);
    return out ? out : CopyIcon(src);
}

static void IconPath(WCHAR *out) {
    if (!IconRel[0] || (IconRel[1] == ':') || IconRel[0] == '\\') lstrcpyW(out, IconRel);
    else wsprintfW(out, L"%s\\%s", Dir, IconRel);
}

// Custom icon from the config if it loads, otherwise the built-in lock.
static BOOL LoadIcons(void) {
    int size = GetSystemMetrics(SM_CXSMICON);
    WCHAR path[MAX_PATH * 2]; HICON on = 0, off = 0;
    IconPath(path);
    if (path[0] && (on = LoadIconFile(path, size)) != 0) off = Grey(on, size);
    BOOL custom = on != 0;
    if (!on) {
        HINSTANCE self = GetModuleHandleW(0);
        on = LoadImageW(self, MAKEINTRESOURCEW(1), IMAGE_ICON, size, size, 0);
        off = LoadImageW(self, MAKEINTRESOURCEW(2), IMAGE_ICON, size, size, 0);
    }
    if (IcoOn) DestroyIcon(IcoOn);
    if (IcoOff) DestroyIcon(IcoOff);
    IcoOn = on; IcoOff = off;
    return custom || !path[0];
}

static void ChooseIcon(void) {
    static BOOL open;
    if (open) return;
    WCHAR file[MAX_PATH] = L"";
    OPENFILENAMEW o = { sizeof o };
    o.hwndOwner = Main;
    o.lpstrFilter = L"Icon or PNG (*.ico, *.png)\0*.ico;*.png\0";
    o.lpstrFile = file; o.nMaxFile = MAX_PATH;
    o.lpstrTitle = L"Choose the DpiTray icon";
    o.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
    open = TRUE;
    BOOL ok = GetOpenFileNameW(&o);
    open = FALSE;
    if (!ok) return;
    lstrcpynW(IconRel, file, MAX_PATH);
    if (!LoadIcons()) { IconRel[0] = 0; LoadIcons(); Balloon(L"That file could not be used as an icon."); }
    SaveConfig(); Refresh();
}

/* ------------------------------------------------------------------ startup */

void Start_(void) {
    HasAvx2 = DetectAvx2();
    CreateMutexW(0, FALSE, L"Local\\" APP L"Single");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND other = FindWindowW(APP L"Main", 0);
        if (other) PostMessageW(other, WM_SHOWUI, 0, 0);
        ExitProcess(0);
    }
    // elevated: no DLL planting (missing on an unpatched Windows 7)
    typedef BOOL (WINAPI *SetDirs)(DWORD);
    SetDirs dirs = (SetDirs)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetDefaultDllDirectories");
    if (dirs) dirs(0x00000800 /* LOAD_LIBRARY_SEARCH_SYSTEM32 */);
    INITCOMMONCONTROLSEX icc = { sizeof icc, ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    GetModuleFileNameW(0, Dir, MAX_PATH);
    for (int i = lstrlenW(Dir) - 1; i > 0; i--) if (Dir[i] == '\\') { Dir[i] = 0; break; }
    wsprintfW(CfgPath, L"%s\\DpiTray.ini", Dir);
    wsprintfW(HostsPath, L"%s\\DpiTray.hosts", Dir);
    LoadConfig();

    WNDCLASSW wc = {0};
    wc.hInstance = GetModuleHandleW(0);
    wc.lpfnWndProc = MainProc; wc.lpszClassName = APP L"Main";
    RegisterClassW(&wc);
    wc.lpfnWndProc = UiProc; wc.lpszClassName = APP L"Ui";
    wc.hCursor = LoadCursorW(0, IDC_ARROW); wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    RegisterClassW(&wc);
    LoadIcons();
    TaskbarMsg = RegisterWindowMessageW(L"TaskbarCreated");
    Main = CreateWindowExW(0, APP L"Main", APP, WS_OVERLAPPED, 0, 0, 0, 0, 0, 0, wc.hInstance, 0);
    ChangeWindowMessageFilterEx(Main, TaskbarMsg, MSGFLT_ALLOW, 0);
    HANDLE map = CreateFileMappingW(INVALID_HANDLE_VALUE, 0, PAGE_READWRITE, 0, STATE_BYTES, L"Local\\" APP L"State");
    if (map) State = MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, 0);

    Child = FindDpi();                 // adopt an instance started elsewhere
    if (Child) { Watch(); RunHash = 0; }
    TrayIcon(NIM_ADD);
    StartWatch();
    Boot = BootEnabled();
    if (Connect && !Child) Start();
    Publish();

    MSG msg;
    while (GetMessageW(&msg, 0, 0, 0) > 0) {
        if (Ui && IsDialogMessageW(Ui, &msg)) continue;
        TranslateMessage(&msg); DispatchMessageW(&msg);
    }
    StopWatch();
    ExitProcess(0);
}
