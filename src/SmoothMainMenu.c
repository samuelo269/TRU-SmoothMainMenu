// SmoothMainMenu - Tomb Raider: Underworld (Steam PC v1.1)
//
// The title screen runs inside the game's movie player. Each pass calls MOVIE_Update (0x4A0F70),
// which blocks in a BinkWait/Sleep(0) loop until the next frame of the 29.97 fps background video
// is due, so the menu and its input are limited to 30 updates per second.
// We hook the only call to it: while no new video frame is due, return at once so the menu is
// redrawn over the current video frame. Only looping movies (the menu background) are affected.
//
// The same loop calls the engine update (0x47AFD0) with a fixed 0.5 per pass, where gameplay passes
// the measured frame time (1.0 = 1/30 s). We scale that step so it advances at the original speed.
//
// Fast start: until the main menu background first plays, every frame of the legal screens counts as
// the longest frame the game itself allows (2.0 = 66 ms), and startup movies are not played. The
// UI timelines (fades, title durations) use their own clock taken from real time, so that clock is
// advanced by 150 ms per frame. The startup sequence still runs in full, so nothing the game sets up on the way is missed.
#include <windows.h>
#include <mmsystem.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

#include "LevelSelect.h"

#define MOD_VERSION "0.9.0"

#define ADDR_MOVIE_UPDATE    0x4A0F70  // int __cdecl(void), returns 1
#define ADDR_CALLSITE_UPDATE 0x4A1455  // only call, in the movie player loop
#define ADDR_ENGINE_UPDATE   0x47AFD0  // char __cdecl(float step)
#define ADDR_CALLSITE_ENGINE 0x4A13E9  // call in the movie player loop
#define ADDR_FRAME_TIME      0xE7F194  // float, measured frame time, 1.0 = 1/30 s
#define ADDR_IAT_BINKWAIT    0x83E3FC
#define ADDR_BINK_HANDLE     0xA039BC
#define ADDR_MOVIE_LOOPING   0xA039DC  // byte, 1 for the main menu background

#define ADDR_FRAME_TIMER     0x5DA230  // void __cdecl(void), measures the frame time
#define ADDR_FRAME_STEP      0xE7F188  // float, frame time scaled by game speed; drives the UI
#define ADDR_PLAY_MOVIE      0x4A12B0  // int __cdecl(const char* name, int loop)

#define ADDR_UI_CLOCK        0x59A800  // void __thiscall(ui), stores the time in seconds at ui+0x54
#define ADDR_CALLSITE_CLOCK  0x5AB9F7  // only call, once per UI update
#define UI_TIME_OFS          0x54
#define STARTUP_UI_STEP      0.150f    // seconds of UI time per frame during startup
#define ADDR_MAIN_STATE      0xE7ED60  // int, 6 = static screen, 10 = main menu
#define ADDR_MENU_STATE      0xFAE8DA  // byte, 0 = legal screens, 1 = intro, 2 = press start, 3 = menu

// Calls made while the startup screens are shown.
static const DWORD kStartupTimerCalls[] = { 0x5DAAB8, 0x5DAE56 };            // static screen, menu state
static const DWORD kStartupMovieCalls[] = { 0x5DAB0F, 0x5D5554, 0x5D6B39 };  // queued movie, intro, queued movie

typedef void (__cdecl *FrameTimer_t)(void);
typedef void (__fastcall *UiClock_t)(char*);  // thiscall without stack arguments
typedef int (__cdecl *PlayMovie_t)(const char*, int);
typedef int (__cdecl *MovieUpdate_t)(void);
typedef int (__stdcall *BinkWait_t)(void*);
typedef char (__cdecl *EngineUpdate_t)(float);

static const unsigned char kUpdatePrologue[] = {
    0x83,0xEC,0x2C, 0xE8,0xD8,0x75,0xFD,0xFF, 0x84,0xC0, 0x0F,0x85,0x6D,0x01,0x00,0x00,
    0xA1,0xBC,0x39,0xA0,0x00, 0x56, 0x8B,0x35,0xFC,0xE3,0x83,0x00 };

static int g_enabled, g_fastStart, g_maxFps, g_log, g_levelSelect, g_listMenu, g_levelSelectKey;
static volatile int g_startup = 1;  // until the main menu background first plays
static DWORD g_loadTime;
static char g_iniPath[MAX_PATH], g_logPath[MAX_PATH];
static LARGE_INTEGER g_freq;

void Log(const char* fmt, ...)
{
    if (!g_log) return;
    FILE* f = fopen(g_logPath, "a");
    if (!f) return;
    SYSTEMTIME t; GetLocalTime(&t);
    fprintf(f, "[%02d:%02d:%02d] ", t.wHour, t.wMinute, t.wSecond);
    va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static int Matches(DWORD addr, const void* bytes, size_t n)
{
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery((void*)addr, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT) return 0;
    if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return 0;
    if (addr + n > (DWORD)mbi.BaseAddress + mbi.RegionSize) return 0;
    return memcmp((void*)addr, bytes, n) == 0;
}

static double Now(void)
{
    LARGE_INTEGER c; QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)g_freq.QuadPart;
}

// Keeps the menu from running at thousands of fps when VSync is off.
static void LimitFps(void)
{
    static double next;
    double step = 1.0 / g_maxFps, now = Now();
    if (next > now && next - now <= step) {
        timeBeginPeriod(1);
        while ((now = Now()) < next) Sleep(next - now > 0.002 ? 1 : 0);
        timeEndPeriod(1);
    }
    next = (next > now - step ? next : now) + step;
}

// Writes the measured rate to the log every 5 seconds, at most 12 times.
static void Measure(int newVideoFrame)
{
    static double start, last;
    static int draws, video, reports;
    double now = Now();
    if (now - last > 1.0) { start = now; draws = video = 0; }  // menu was (re)entered
    last = now;
    draws++; video += newVideoFrame;
    if (now - start < 5.0) return;
    if (reports < 12) {
        reports++;
        Log("Main menu: %.1f fps (background video %.1f fps)", draws / (now - start), video / (now - start));
    }
    start = now; draws = video = 0;
}

static double SinceLoad(void) { return (GetTickCount() - g_loadTime) / 1000.0; }

static int __cdecl Hook_MovieUpdate(void)
{
    void* bink = *(void**)ADDR_BINK_HANDLE;
    if (!bink || !*(unsigned char*)ADDR_MOVIE_LOOPING) return ((MovieUpdate_t)ADDR_MOVIE_UPDATE)();

    if (g_startup) {
        g_startup = 0;
        Log("Main menu reached %.1f s after the mod loaded", SinceLoad());
    }
    LevelSelect_MenuTick();
    if (g_enabled) {
        LimitFps();
        if ((*(BinkWait_t*)ADDR_IAT_BINKWAIT)(bink)) {
            Measure(0);
            return 1;
        }
    }
    int r = ((MovieUpdate_t)ADDR_MOVIE_UPDATE)();
    Measure(1);
    return r;
}

static char __cdecl Hook_EngineUpdate(float step)
{
    if (*(unsigned char*)ADDR_MOVIE_LOOPING) {
        float t = *(float*)ADDR_FRAME_TIME;
        if (t > 0.0f && t < 1.0f) step *= t;  // never larger than the original step
    }
    return ((EngineUpdate_t)ADDR_ENGINE_UPDATE)(step);
}

static void __cdecl Hook_FrameTimer(void)
{
    ((FrameTimer_t)ADDR_FRAME_TIMER)();
    float t = *(float*)ADDR_FRAME_TIME;
    if (g_startup && t > 0.0f && t < 2.0f) {
        *(float*)ADDR_FRAME_STEP *= 2.0f / t;
        *(float*)ADDR_FRAME_TIME = 2.0f;
    }
}

static void __fastcall Hook_UiClock(char* ui)
{
    static float last, extra;
    ((UiClock_t)ADDR_UI_CLOCK)(ui);
    float now = *(float*)(ui + UI_TIME_OFS), step = now - last;
    if (g_startup) {
        static int mainState = -1, menuState = -1, count;
        int ms = *(int*)ADDR_MAIN_STATE, mn = *(unsigned char*)ADDR_MENU_STATE;
        if ((ms != mainState || mn != menuState) && count++ < 40)
            Log("Startup: %.1f s, game state %d, menu state %d", SinceLoad(), ms, mn);
        mainState = ms; menuState = mn;
        if (last > 0.0f && step >= 0.0f && step < STARTUP_UI_STEP) extra += STARTUP_UI_STEP - step;
    }
    last = now;
    *(float*)(ui + UI_TIME_OFS) = now + extra;  // the offset stays, so the clock never jumps back
}

static int __cdecl Hook_PlayMovie(const char* name, int loop)
{
    if (!g_startup) return ((PlayMovie_t)ADDR_PLAY_MOVIE)(name, loop);
    Log("Fast start: skipped movie \"%s\"", name);
    return 1;  // same as a movie that finished
}

int CallsTarget(DWORD site, DWORD target)
{
    unsigned char call[5] = { 0xE8 };
    *(DWORD*)(call + 1) = target - (site + 5);
    return Matches(site, call, sizeof call);
}

int PatchCall(DWORD site, void* hook)
{
    DWORD old;
    if (!VirtualProtect((void*)site, 5, PAGE_EXECUTE_READWRITE, &old)) return 0;
    *(DWORD*)(site + 1) = (DWORD)hook - (site + 5);
    VirtualProtect((void*)site, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void*)site, 5);
    return 1;
}

static void InstallFastStart(void)
{
    const int nt = sizeof kStartupTimerCalls / sizeof *kStartupTimerCalls;
    const int nm = sizeof kStartupMovieCalls / sizeof *kStartupMovieCalls;
    int ok = 1;
    for (int i = 0; i < nt; i++) ok &= CallsTarget(kStartupTimerCalls[i], ADDR_FRAME_TIMER);
    for (int i = 0; i < nm; i++) ok &= CallsTarget(kStartupMovieCalls[i], ADDR_PLAY_MOVIE);
    ok &= CallsTarget(ADDR_CALLSITE_CLOCK, ADDR_UI_CLOCK);
    if (!ok) { Log("WARNING: startup code bytes differ, fast start disabled"); return; }
    for (int i = 0; i < nt; i++) ok &= PatchCall(kStartupTimerCalls[i], (void*)Hook_FrameTimer);
    for (int i = 0; i < nm; i++) ok &= PatchCall(kStartupMovieCalls[i], (void*)Hook_PlayMovie);
    ok &= PatchCall(ADDR_CALLSITE_CLOCK, (void*)Hook_UiClock);
    Log(ok ? "Hooked the startup screens (fast start)" : "WARNING: could not patch all startup calls");
}

static DWORD WINAPI PatchThread(LPVOID unused)
{
    (void)unused;
    // tru.exe is SteamStub-encrypted on disk; wait until the code is decrypted in memory.
    for (int i = 0; i < 12000 && !Matches(ADDR_MOVIE_UPDATE, kUpdatePrologue, sizeof kUpdatePrologue); i++) Sleep(5);
    if (!Matches(ADDR_MOVIE_UPDATE, kUpdatePrologue, sizeof kUpdatePrologue) ||
        !CallsTarget(ADDR_CALLSITE_UPDATE, ADDR_MOVIE_UPDATE) ||
        !CallsTarget(ADDR_CALLSITE_ENGINE, ADDR_ENGINE_UPDATE)) {
        Log("ERROR: unsupported tru.exe version (code bytes differ). Nothing patched.");
        return 0;
    }
    if (g_fastStart) InstallFastStart();
    // Time step first, so the faster loop never runs with the unscaled step.
    if ((g_enabled && !PatchCall(ADDR_CALLSITE_ENGINE, (void*)Hook_EngineUpdate)) ||
        !PatchCall(ADDR_CALLSITE_UPDATE, (void*)Hook_MovieUpdate)) {
        Log("ERROR: could not patch the game code");
        return 0;
    }
    Log("Hooked the main menu video update");
    LevelSelect_Init(g_levelSelect, g_levelSelectKey, g_listMenu);
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinst);
        QueryPerformanceFrequency(&g_freq);
        char path[MAX_PATH];
        GetModuleFileNameA(hinst, path, MAX_PATH);
        char* dot = strrchr(path, '.');
        if (dot) *dot = 0;
        snprintf(g_iniPath, sizeof g_iniPath, "%s.ini", path);
        snprintf(g_logPath, sizeof g_logPath, "%s.log", path);
        g_enabled = GetPrivateProfileIntA("SmoothMainMenu", "Enabled", 1, g_iniPath);
        g_loadTime = GetTickCount();
        g_fastStart = GetPrivateProfileIntA("SmoothMainMenu", "FastStart", 1, g_iniPath);
        g_maxFps  = GetPrivateProfileIntA("SmoothMainMenu", "MaxFPS", 240, g_iniPath);
        g_levelSelect    = GetPrivateProfileIntA("SmoothMainMenu", "LevelSelect", 1, g_iniPath);
        g_listMenu       = GetPrivateProfileIntA("SmoothMainMenu", "ListMenu", 1, g_iniPath);
        g_levelSelectKey = GetPrivateProfileIntA("SmoothMainMenu", "LevelSelectKey", 'L', g_iniPath);
        g_log     = GetPrivateProfileIntA("SmoothMainMenu", "Log", 1, g_iniPath);
        if (g_maxFps < 30 || g_maxFps > 1000) g_maxFps = 240;
        DeleteFileA(g_logPath);
        Log("SmoothMainMenu v" MOD_VERSION " loaded (enabled=%d, fastStart=%d, maxFps=%d)", g_enabled, g_fastStart, g_maxFps);
        HANDLE h = CreateThread(NULL, 0, PatchThread, NULL, 0, NULL);
        if (h) CloseHandle(h);
    }
    return TRUE;
}
