/*
 * Win32 compatibility implementation over SDL2 + POSIX (Linux port).
 * See compat/windows.h for the declared surface.
 */
#include "windows.h"
#undef fopen
#undef CreateFile
#undef CreateWindow
#undef GetMessage
#undef PeekMessage
#undef DispatchMessage
#undef DeleteFile
#undef GetModuleFileName
#undef SetCurrentDirectory
#undef GetCurrentDirectory
#undef MessageBox
#undef TextOut
#undef DrawText
#undef LoadCursor
#undef LoadIcon
#undef LoadImage
#undef MapVirtualKey
#undef RegisterClass
#undef RegisterClassEx
#undef CreateWindowEx
#undef PostMessage
#undef SendMessage
#undef DefWindowProc
#undef GetTextExtentPoint
#undef CreateFont
#undef GetObject
#undef ChangeDisplaySettings
#undef wsprintf

#include <GL/gl.h>
#include <deque>
#include <map>
#include <string>
#include <sys/wait.h>
#include <set>
#include <string>
#include <vector>
#include <fnmatch.h>
#include <sched.h>

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

int __argc = 0;
char** __argv = nullptr;

static SDL_Window* g_mainWindow = nullptr;
static WNDPROC g_wndproc = nullptr;
static std::deque<MSG> g_queue;
static bool g_paintDirty = false;
static int g_cursorCount = 1;

/* Logical (1024x768 / 800x600) presentation size for fullscreen
 * letterboxing; 0 = inactive (windowed, 1:1). */
static int g_logW = 0, g_logH = 0;
static int g_vpX = 0, g_vpY = 0, g_vpW = 0, g_vpH = 0;

/* Fit-to-window transform used when no GL letterbox is active
 * (the launcher menu, logical 1024x768): on a smaller panel
 * (handheld 640x480) the menu DIB is scaled to fit with bars,
 * and cursor coordinates must round-trip through the same fit. */
static void menu_fit_rect(int& ox, int& oy, float& s)
{
    int w = 1024, h = 768;
    if (g_mainWindow) SDL_GetWindowSize(g_mainWindow, &w, &h);
    float sx = w / 1024.f, sy = h / 768.f;
    s = sx < sy ? sx : sy;
    if (s <= 0.f) s = 1.f;
    ox = (w - (int)(1024 * s)) / 2;
    oy = (h - (int)(768 * s)) / 2;
}

static void phys_to_logical(int& x, int& y)
{
    if (!g_logW) {
        int ox, oy; float s;
        menu_fit_rect(ox, oy, s);
        if (s == 1.f && !ox && !oy) return;
        x = (int)((x - ox) / s);
        y = (int)((y - oy) / s);
        if (x < 0) x = 0;
        if (y < 0) y = 0;
        if (x > 1023) x = 1023;
        if (y > 767) y = 767;
        return;
    }
    if (g_vpW <= 0) return;
    x = (int)((x - g_vpX) * (float)g_logW / (float)g_vpW);
    y = (int)((y - g_vpY) * (float)g_logH / (float)g_vpH);
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= g_logW) x = g_logW - 1;
    if (y >= g_logH) y = g_logH - 1;
}

static void logical_to_phys(int& x, int& y)
{
    if (!g_logW) {
        int ox, oy; float s;
        menu_fit_rect(ox, oy, s);
        x = ox + (int)(x * s);
        y = oy + (int)(y * s);
        return;
    }
    if (g_vpW <= 0) return;
    x = g_vpX + (int)((x * (float)g_vpW) / (float)g_logW);
    y = g_vpY + (int)((y * (float)g_vpH) / (float)g_logH);
}

void WinCompat_SetFullscreen(BOOL on)
{
    if (g_mainWindow)
        SDL_SetWindowFullscreen(g_mainWindow, on ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
}

void WinCompat_ApplyViewport(int logicalW, int logicalH)
{
    g_logW = logicalW;
    g_logH = logicalH;
    int dw = logicalW, dh = logicalH;
    if (g_mainWindow) SDL_GL_GetDrawableSize(g_mainWindow, &dw, &dh);
    float sx = dw / (float)logicalW;
    float sy = dh / (float)logicalH;
    float s = sx < sy ? sx : sy;
    g_vpW = (int)(logicalW * s);
    g_vpH = (int)(logicalH * s);
    g_vpX = (dw - g_vpW) / 2;
    g_vpY = (dh - g_vpH) / 2;
    glViewport(g_vpX, g_vpY, g_vpW, g_vpH);
}

struct ProcInfo {
    pid_t pid;
    int status;
    bool reaped;
};
static std::map<HANDLE, ProcInfo*> g_procs;

/* ================= paths ================= */

static std::string translate_path(const char* path)
{
    std::string p = path ? path : "";
    for (char& c : p) if (c == '\\') c = '/';
    return p;
}

static bool path_stat(const std::string& p, struct stat* st)
{
    return ::stat(p.c_str(), st) == 0;
}

/* Resolve a path component-by-component case-insensitively (the game
 * data was authored for FAT/NTFS case-insensitive filesystems). */
static std::string resolve_ci_path(const std::string& path)
{
    struct stat st;
    if (path_stat(path, &st)) return path;
    bool absolute = !path.empty() && path[0] == '/';
    std::vector<std::string> parts;
    size_t i = 0;
    while (i < path.size()) {
        size_t j = path.find('/', i);
        if (j == std::string::npos) j = path.size();
        if (j > i) parts.push_back(path.substr(i, j - i));
        i = j + 1;
    }
    std::string cur = absolute ? "/" : ".";
    for (const std::string& part : parts) {
        if (part == ".") continue;
        if (part == "..") { cur += "/.."; continue; }
        std::string cand = cur + "/" + part;
        if (path_stat(cand, &st)) { cur = cand; continue; }
        DIR* d = opendir(cur.c_str());
        if (!d) return path;
        bool found = false;
        while (dirent* e = readdir(d)) {
            if (strcasecmp(e->d_name, part.c_str()) == 0) {
                cur += "/"; cur += e->d_name; found = true; break;
            }
        }
        closedir(d);
        if (!found) return path;
    }
    return cur;
}

extern "C" FILE* __real_fopen(const char* path, const char* mode);

FILE* linux_fopen(const char* path, const char* mode)
{
    std::string p = translate_path(path);
    std::string r = resolve_ci_path(p);
    FILE* f = __real_fopen(r.c_str(), mode);
    if (!f && r != p) f = __real_fopen(p.c_str(), mode);
    return f;
}

/* Link-time wrap (-Wl,--wrap=fopen): redirects every fopen reference
 * from game/menu objects, including TUs where libstdc++ <cstdio>
 * undef'ed our fopen macro. */
extern "C" FILE* __wrap_fopen(const char* path, const char* mode)
{
    return linux_fopen(path, mode);
}

static std::string resolve_for_io(const char* path)
{
    return resolve_ci_path(translate_path(path));
}

/* ================= last error ================= */

static thread_local DWORD g_lastError = 0;
DWORD GetLastError(void) { return g_lastError; }
void SetLastError(DWORD code) { g_lastError = code; }

/* ================= dynamic loading ================= */

/* The game/menu audio loaders dlopen "a_soft.dll" by name. On Linux
 * that name maps to a magic handle whose exports resolve (via
 * RTLD_DEFAULT, requires -Wl,--export-dynamic) to the native OpenAL
 * backend in Audio_Linux.cpp - same symbols, same behaviour. */
#define AUDIO_FAKE_HANDLE ((HINSTANCE)(intptr_t)0xA57)

HINSTANCE LoadLibraryA(LPCSTR lpLibFileName)
{
    if (!lpLibFileName) return nullptr;
    if (strcasestr(lpLibFileName, "a_soft") || strcasestr(lpLibFileName, "a_oal") ||
        strcasestr(lpLibFileName, "a_ds3d") || strcasestr(lpLibFileName, "a_a3d") ||
        strcasestr(lpLibFileName, "a_eax"))
        return AUDIO_FAKE_HANDLE;
    void* h = dlopen(lpLibFileName, RTLD_NOW | RTLD_LOCAL);
    if (!h) {
        /* Try the bare name and a .so suffix variant. */
        h = dlopen(lpLibFileName, RTLD_NOW | RTLD_LOCAL);
    }
    if (!h) { SetLastError(ERROR_FILE_NOT_FOUND); return nullptr; }
    return (HINSTANCE)h;
}

FARPROC GetProcAddress(HINSTANCE hModule, LPCSTR lpProcName)
{
    if (!lpProcName) return nullptr;
    if (hModule == AUDIO_FAKE_HANDLE)
        return (FARPROC)dlsym(RTLD_DEFAULT, lpProcName);
    if (!hModule) return nullptr;
    return (FARPROC)dlsym(hModule, lpProcName);
}

BOOL FreeLibrary(HINSTANCE hLibModule)
{
    if (!hLibModule || hLibModule == AUDIO_FAKE_HANDLE) return TRUE;
    return dlclose(hLibModule) == 0 ? TRUE : FALSE;
}

/* ================= file IO ================= */

static std::set<void*> g_fileHandles;
static std::set<void*> g_findHandles;

HANDLE CreateFileA(LPCSTR lpFileName, DWORD dwDesiredAccess, DWORD,
                   void*, DWORD dwCreateDisposition,
                   DWORD, HANDLE)
{
    bool rd = (dwDesiredAccess & GENERIC_READ) != 0;
    bool wr = (dwDesiredAccess & GENERIC_WRITE) != 0;
    const char* mode = "rb";
    if (wr && !rd)
        mode = (dwCreateDisposition == CREATE_ALWAYS || dwCreateDisposition == TRUNCATE_EXISTING) ? "wb" : "r+b";
    else if (wr && rd)
        mode = "r+b";
    std::string p = resolve_for_io(lpFileName);
    FILE* f = ::fopen(p.c_str(), mode);
    if (!f && wr) f = ::fopen(p.c_str(), "w+b");
    if (!f) { SetLastError(ERROR_FILE_NOT_FOUND); return INVALID_HANDLE_VALUE; }
    g_fileHandles.insert((void*)f);
    return (HANDLE)f;
}

BOOL ReadFile(HANDLE hFile, LPVOID lpBuffer, DWORD nNumberOfBytesToRead,
              LPDWORD lpNumberOfBytesRead, void*)
{
    if (!hFile || hFile == INVALID_HANDLE_VALUE) { if (lpNumberOfBytesRead) *lpNumberOfBytesRead = 0; return FALSE; }
    size_t r = fread(lpBuffer, 1, nNumberOfBytesToRead, (FILE*)hFile);
    if (lpNumberOfBytesRead) *lpNumberOfBytesRead = (DWORD)r;
    return TRUE;
}

BOOL WriteFile(HANDLE hFile, LPCVOID lpBuffer, DWORD nNumberOfBytesToWrite,
               LPDWORD lpNumberOfBytesWritten, void*)
{
    if (!hFile || hFile == INVALID_HANDLE_VALUE) { if (lpNumberOfBytesWritten) *lpNumberOfBytesWritten = 0; return FALSE; }
    size_t w = fwrite(lpBuffer, 1, nNumberOfBytesToWrite, (FILE*)hFile);
    fflush((FILE*)hFile);
    if (lpNumberOfBytesWritten) *lpNumberOfBytesWritten = (DWORD)w;
    return w == nNumberOfBytesToWrite ? TRUE : FALSE;
}

DWORD SetFilePointer(HANDLE hFile, LONG lDistanceToMove, LONG* lpDistanceToMoveHigh, DWORD dwMoveMethod)
{
    int whence = (dwMoveMethod == FILE_CURRENT) ? SEEK_CUR : (dwMoveMethod == FILE_END) ? SEEK_END : SEEK_SET;
    if (lDistanceToMove && lpDistanceToMoveHigh) {
        /* 64-bit distance assembled from the pair. */
        int64_t dist = (int64_t)(uint32_t)lDistanceToMove | ((int64_t)(uint32_t)*lpDistanceToMoveHigh << 32);
        if (fseeko((FILE*)hFile, (off_t)dist, whence) != 0) return (DWORD)-1;
    } else {
        if (fseeko((FILE*)hFile, (off_t)lDistanceToMove, whence) != 0) return (DWORD)-1;
    }
    off_t pos = ftello((FILE*)hFile);
    if (lpDistanceToMoveHigh) *lpDistanceToMoveHigh = (LONG)(pos >> 32);
    return (DWORD)(pos & 0xFFFFFFFF);
}

DWORD GetFileSize(HANDLE hFile, DWORD* lpFileSizeHigh)
{
    if (!hFile || hFile == INVALID_HANDLE_VALUE) return (DWORD)-1;
    FILE* f = (FILE*)hFile;
    long cur = ftell(f);
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, cur, SEEK_SET);
    if (lpFileSizeHigh) *lpFileSizeHigh = (DWORD)((uint64_t)sz >> 32);
    return (DWORD)sz;
}

struct FindState {
    DIR* dir;
    std::string dirPath;
    std::string mask;
    std::vector<std::string> names;
    size_t index;
};

static void fill_find_data(const std::string& full, const std::string& name, LPWIN32_FIND_DATAA d)
{
    memset(d, 0, sizeof(*d));
    struct stat st;
    if (path_stat(full, &st)) {
        d->dwFileAttributes = S_ISDIR(st.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_ARCHIVE;
        d->nFileSizeLow = (DWORD)(st.st_size & 0xFFFFFFFFU);
        d->nFileSizeHigh = (DWORD)((uint64_t)st.st_size >> 32);
    }
    strncpy(d->cFileName, name.c_str(), sizeof(d->cFileName) - 1);
}

HANDLE FindFirstFileA(LPCSTR lpFileName, void* lpFindFileData)
{
    std::string p = translate_path(lpFileName);
    std::string dirPart = ".", mask = p;
    size_t slash = p.find_last_of('/');
    if (slash != std::string::npos) {
        dirPart = resolve_ci_path(p.substr(0, slash));
        mask = p.substr(slash + 1);
    }
    DIR* d = opendir(dirPart.c_str());
    if (!d) { SetLastError(ERROR_FILE_NOT_FOUND); return INVALID_HANDLE_VALUE; }
    FindState* fs = new FindState();
    fs->dir = d; fs->dirPath = dirPart; fs->mask = mask; fs->index = 0;
    while (dirent* e = readdir(d)) {
        if (fnmatch(mask.c_str(), e->d_name, 0) == 0)
            fs->names.push_back(e->d_name);
    }
    if (fs->names.empty()) {
        closedir(d); delete fs;
        SetLastError(ERROR_NO_MORE_FILES);
        return INVALID_HANDLE_VALUE;
    }
    g_findHandles.insert(fs);
    fill_find_data(fs->dirPath + "/" + fs->names[0], fs->names[0], (LPWIN32_FIND_DATAA)lpFindFileData);
    fs->index = 1;
    return (HANDLE)fs;
}

BOOL FindNextFileA(HANDLE hFindFile, void* lpFindFileData)
{
    FindState* fs = (FindState*)hFindFile;
    if (!fs || fs->index >= fs->names.size()) { SetLastError(ERROR_NO_MORE_FILES); return FALSE; }
    const std::string& name = fs->names[fs->index++];
    fill_find_data(fs->dirPath + "/" + name, name, (LPWIN32_FIND_DATAA)lpFindFileData);
    return TRUE;
}

BOOL FindClose(HANDLE hFindFile)
{
    FindState* fs = (FindState*)hFindFile;
    if (fs) { if (fs->dir) closedir(fs->dir); g_findHandles.erase(fs); delete fs; }
    return TRUE;
}

BOOL CloseHandle(HANDLE hObject)
{
    if (!hObject || hObject == INVALID_HANDLE_VALUE) return FALSE;
    auto pit = g_procs.find(hObject);
    if (pit != g_procs.end()) {
        delete pit->second;
        g_procs.erase(pit);
        return TRUE;
    }
    if (g_findHandles.count(hObject)) return FindClose(hObject);
    if (g_fileHandles.count(hObject)) {
        g_fileHandles.erase(hObject);
        return fclose((FILE*)hObject) == 0 ? TRUE : FALSE;
    }
    return TRUE; /* thread/heap/misc handles: nothing to do */
}

DWORD GetFileAttributesA(LPCSTR lpFileName)
{
    std::string p = resolve_for_io(lpFileName);
    struct stat st;
    if (!path_stat(p, &st)) return INVALID_FILE_ATTRIBUTES;
    return S_ISDIR(st.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_ARCHIVE;
}

BOOL DeleteFileA(LPCSTR lpFileName)
{
    std::string p = resolve_for_io(lpFileName);
    return ::unlink(p.c_str()) == 0 ? TRUE : FALSE;
}

/* ================= heap ================= */

HANDLE GetProcessHeap(void) { return (HANDLE)(intptr_t)1; }
HANDLE HeapCreate(DWORD, SIZE_T, SIZE_T) { return (HANDLE)(intptr_t)1; }

LPVOID HeapAlloc(HANDLE, DWORD dwFlags, SIZE_T dwBytes)
{
    void* raw = malloc(dwBytes + 16);
    if (!raw) return nullptr;
    *(SIZE_T*)raw = dwBytes;
    void* out = (char*)raw + 16;
    if (dwFlags & HEAP_ZERO_MEMORY) memset(out, 0, dwBytes);
    return out;
}

SIZE_T HeapSize(HANDLE, DWORD, LPCVOID mem)
{
    if (!mem) return 0;
    return *(const SIZE_T*)((const char*)mem - 16);
}

BOOL HeapFree(HANDLE, DWORD, LPVOID lpMem)
{
    if (!lpMem) return FALSE;
    free((char*)lpMem - 16);
    return TRUE;
}

/* ================= time / sleep ================= */

DWORD timeGetTime(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t ms = (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL;
    return (DWORD)(ms & 0xFFFFFFFFULL);
}

DWORD GetTickCount(void) { return timeGetTime(); }

void Sleep(DWORD dwMilliseconds)
{
    if (dwMilliseconds == 0) { sched_yield(); return; }
    struct timespec req{ (time_t)(dwMilliseconds / 1000), (long)((dwMilliseconds % 1000) * 1000000L) }, rem;
    while (nanosleep(&req, &rem) != 0 && errno == EINTR) req = rem;
}

/* ================= threads ================= */

uintptr_t _beginthread(void (*start)(void*), unsigned, void* arg)
{
    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    int r = pthread_create(&th, &attr, (void* (*)(void*))start, arg);
    pthread_attr_destroy(&attr);
    return r == 0 ? (uintptr_t)th : 0;
}

uintptr_t _beginthreadex(void*, unsigned, unsigned(__stdcall* start)(void*), void* arg, unsigned, unsigned* thrdaddr)
{
    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    int r = pthread_create(&th, &attr, (void* (*)(void*))start, arg);
    pthread_attr_destroy(&attr);
    if (thrdaddr) *thrdaddr = (unsigned)(uintptr_t)th;
    return r == 0 ? (uintptr_t)th : 0;
}

HANDLE CreateThread(void*, SIZE_T, LPTHREAD_START_ROUTINE lpStartAddress, LPVOID lpParameter,
                    DWORD, LPDWORD lpThreadId)
{
    pthread_t th;
    int r = pthread_create(&th, nullptr, lpStartAddress, lpParameter);
    if (r != 0) return nullptr;
    if (lpThreadId) *lpThreadId = (DWORD)(uintptr_t)th;
    return (HANDLE)(uintptr_t)th;
}

BOOL TerminateThread(HANDLE, DWORD) { return TRUE; }
BOOL SetThreadPriority(HANDLE, int) { return TRUE; }
HANDLE GetCurrentProcess(void) { return (HANDLE)(intptr_t)1; }
DWORD GetCurrentThreadId(void) { return (DWORD)(uintptr_t)pthread_self(); }
BOOL SetPriorityClass(HANDLE, DWORD) { return TRUE; }

LONG InterlockedIncrement(volatile LONG* lpAddend) { return __sync_add_and_fetch(lpAddend, 1); }
LONG InterlockedDecrement(volatile LONG* lpAddend) { return __sync_sub_and_fetch(lpAddend, 1); }
LONG InterlockedExchange(volatile LONG* lpTarget, LONG value) { return __sync_lock_test_and_set(lpTarget, value); }
LONG InterlockedCompareExchange(volatile LONG* dest, LONG exchange, LONG comparand)
{
    return __sync_val_compare_and_swap(dest, comparand, exchange);
}

/* ================= misc ================= */

int wsprintfA(LPSTR lpOut, LPCSTR lpFmt, ...)
{
    va_list ap;
    va_start(ap, lpFmt);
    int r = vsnprintf(lpOut, 4096, lpFmt, ap);
    va_end(ap);
    return r;
}

int MessageBoxA(HWND hWnd, LPCSTR lpText, LPCSTR lpCaption, UINT)
{
    fprintf(stderr, "[MessageBox] %s: %s\n", lpCaption ? lpCaption : "", lpText ? lpText : "");
    fflush(stderr);
    if (g_mainWindow)
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, lpCaption ? lpCaption : "", lpText ? lpText : "", g_mainWindow);
    return IDOK;
}

DWORD GetModuleFileNameA(HINSTANCE, LPSTR lpFilename, DWORD nSize)
{
    ssize_t r = readlink("/proc/self/exe", lpFilename, nSize > 0 ? nSize - 1 : 0);
    if (r < 0) { if (nSize) lpFilename[0] = 0; SetLastError(ERROR_FILE_NOT_FOUND); return 0; }
    if (nSize) lpFilename[r] = 0;
    return (DWORD)r;
}

BOOL SetCurrentDirectoryA(LPCSTR lpPathName)
{
    return ::chdir(translate_path(lpPathName).c_str()) == 0 ? TRUE : FALSE;
}

DWORD GetCurrentDirectoryA(DWORD nBufferLength, LPSTR lpBuffer)
{
    char tmp[4096];
    if (!getcwd(tmp, sizeof(tmp))) return 0;
    DWORD len = (DWORD)strlen(tmp);
    if (lpBuffer && nBufferLength > len) strcpy(lpBuffer, tmp);
    return len;
}

void GetLocalTime(SYSTEMTIME* lpSystemTime)
{
    if (!lpSystemTime) return;
    time_t t = time(nullptr);
    struct tm tmv;
    localtime_r(&t, &tmv);
    lpSystemTime->wYear = (WORD)(tmv.tm_year + 1900);
    lpSystemTime->wMonth = (WORD)(tmv.tm_mon + 1);
    lpSystemTime->wDayOfWeek = (WORD)tmv.tm_wday;
    lpSystemTime->wDay = (WORD)tmv.tm_mday;
    lpSystemTime->wHour = (WORD)tmv.tm_hour;
    lpSystemTime->wMinute = (WORD)tmv.tm_min;
    lpSystemTime->wSecond = (WORD)tmv.tm_sec;
    lpSystemTime->wMilliseconds = 0;
}

/* ================= processes (menu launcher) ================= */

static const char* translate_exe_name(const char* app, std::string& storage)
{
    if (!app) return app;
    std::string low = app;
    for (char& c : low) c = (char)tolower((unsigned char)c);
    if (low.find("v_gl") != std::string::npos || low.find("v_dx9") != std::string::npos) {
        storage = "./carnivores_gl";
        return storage.c_str();
    }
    if (low.find("v_soft") != std::string::npos) {
        /* No software renderer build on Linux; launch the GL game. */
        storage = "./carnivores_gl";
        return storage.c_str();
    }
    return app;
}

BOOL CreateProcessA(LPCSTR lpApplicationName, LPSTR lpCommandLine, void*,
                    void*, BOOL, DWORD, void*, LPCSTR,
                    LPSTARTUPINFOA, LPPROCESS_INFORMATION lpProcessInformation)
{
    std::string exeStorage;
    std::string exe = translate_exe_name(lpApplicationName, exeStorage) ? exeStorage : "";
    if (exe.empty() && lpApplicationName) exe = lpApplicationName;
    if (exe.empty() && lpCommandLine) {
        /* First token of the command line is the executable. */
        std::string cmd = lpCommandLine;
        size_t sp = cmd.find(' ');
        exe = translate_exe_name(cmd.substr(0, sp).c_str(), exeStorage) ? exeStorage : cmd.substr(0, sp);
    }
    if (!exe.empty()) {
        std::string resolved = resolve_for_io(exe.c_str());
        /* Case-insensitive drvfs/NTFS may already resolve; use exe as-is
         * when the resolved candidate is not executable. */
        if (::access(resolved.c_str(), X_OK) != 0 && ::access(exe.c_str(), X_OK) == 0)
            resolved = exe;
        exe = resolved;
    }
    if (exe.empty() || ::access(exe.c_str(), X_OK) != 0) {
        SetLastError(ERROR_FILE_NOT_FOUND);
        return FALSE;
    }
    /* Build argv from the command line (skip argv[0] token = exe name). */
    std::vector<std::string> args;
    if (lpCommandLine) {
        std::string cmd = lpCommandLine;
        /* Drop the leading executable token if present. */
        std::string first = cmd.substr(0, cmd.find(' '));
        std::string lowFirst = first;
        for (char& c : lowFirst) c = (char)tolower((unsigned char)c);
        if (lowFirst.find("v_gl") != std::string::npos || lowFirst.find("v_dx9") != std::string::npos ||
            lowFirst.find("v_soft") != std::string::npos || lowFirst == exe) {
            size_t sp = cmd.find(' ');
            cmd = (sp == std::string::npos) ? std::string() : cmd.substr(sp + 1);
        }
        size_t i = 0;
        while (i < cmd.size()) {
            while (i < cmd.size() && isspace((unsigned char)cmd[i])) i++;
            if (i >= cmd.size()) break;
            size_t j = cmd.find(' ', i);
            if (j == std::string::npos) j = cmd.size();
            args.push_back(cmd.substr(i, j - i));
            i = j + 1;
        }
    }
    pid_t pid = fork();
    if (pid < 0) { SetLastError(ERROR_FILE_NOT_FOUND); return FALSE; }
    if (pid == 0) {
        std::vector<char*> argv;
        argv.push_back((char*)exe.c_str());
        for (auto& a : args) argv.push_back((char*)a.c_str());
        argv.push_back(nullptr);
        execv(exe.c_str(), argv.data());
        _exit(127);
    }
    ProcInfo* info = new ProcInfo();
    info->pid = pid;
    info->status = 0;
    info->reaped = false;
    if (lpProcessInformation) {
        lpProcessInformation->hProcess = (HANDLE)info;
        lpProcessInformation->hThread = (HANDLE)(intptr_t)2;
        lpProcessInformation->dwProcessId = (DWORD)pid;
        lpProcessInformation->dwThreadId = 0;
    }
    g_procs[(HANDLE)info] = info;
    return TRUE;
}

DWORD WaitForSingleObject(HANDLE hHandle, DWORD dwMilliseconds)
{
    auto it = g_procs.find(hHandle);
    if (it == g_procs.end()) return WAIT_FAILED;
    ProcInfo* info = it->second;
    if (info->reaped) return WAIT_OBJECT_0;
    if (dwMilliseconds == INFINITE) {
        int st = 0;
        while (waitpid(info->pid, &st, 0) < 0 && errno == EINTR) {}
        info->status = st;
        info->reaped = true;
        return WAIT_OBJECT_0;
    }
    DWORD waited = 0;
    for (;;) {
        int st = 0;
        pid_t r = waitpid(info->pid, &st, WNOHANG);
        if (r == info->pid) {
            info->status = st;
            info->reaped = true;
            return WAIT_OBJECT_0;
        }
        if (waited >= dwMilliseconds) return WAIT_TIMEOUT;
        struct timespec ts{ 0, 10 * 1000 * 1000 };
        nanosleep(&ts, nullptr);
        waited += 10;
    }
}

BOOL GetExitCodeProcess(HANDLE hProcess, LPDWORD lpExitCode)
{
    auto it = g_procs.find(hProcess);
    if (it == g_procs.end() || !lpExitCode) return FALSE;
    ProcInfo* info = it->second;
    if (!info->reaped) *lpExitCode = STILL_ACTIVE;
    else if (WIFEXITED(info->status)) *lpExitCode = (DWORD)WEXITSTATUS(info->status);
    else if (WIFSIGNALED(info->status)) *lpExitCode = 128 + (DWORD)WTERMSIG(info->status);
    else *lpExitCode = 0;
    return TRUE;
}

LONG GetWindowLongA(HWND, int nIndex)
{
    if (nIndex == GWL_STYLE) return (LONG)WS_OVERLAPPEDWINDOW;
    return 0;
}

BOOL AdjustWindowRect(LPRECT, DWORD, BOOL)
{
    /* SDL window size is the client size; nothing to add. */
    return TRUE;
}

BOOL SetWindowTextA(HWND hWnd, LPCSTR lpString)
{
    if (hWnd && lpString) SDL_SetWindowTitle(hWnd, lpString);
    return TRUE;
}

BOOL UnregisterClassA(LPCSTR, HINSTANCE) { return TRUE; }

extern std::string errordialog_str __attribute__((weak));
static std::string* wincompat_errordialog_str_ref(void)
{
    return &errordialog_str ? &errordialog_str : nullptr;
}

INT_PTR DialogBox(HINSTANCE, LPCSTR, HWND hWndParent, DLGPROC)
{
    /* Resource dialogs are not supported; surface the error text the
     * menu prepared (if linked) as a plain message box. */
    const char* text = "";
    if (std::string* s = wincompat_errordialog_str_ref()) text = s->c_str();
    MessageBoxA(hWndParent, text, "Carnivores", MB_OK);
    return IDOK;
}

BOOL SetDlgItemText(HWND, int, LPCSTR) { return TRUE; }
BOOL EndDialog(HWND, INT_PTR) { return TRUE; }

/* waveOut stubs: the only user is a diagnostic device check in the
 * menu ("Currently unused"); report no devices, always succeed. */
UINT waveInGetNumDevs(void) { return 0; }
UINT waveOutGetNumDevs(void) { return 0; }
MMRESULT waveOutOpen(HWAVEOUT* phwo, UINT, const WAVEFORMATEX*, DWORD_PTR, DWORD_PTR, DWORD)
{
    if (phwo) *phwo = (HWAVEOUT)(intptr_t)1;
    return MMSYSERR_NOERROR;
}
MMRESULT waveOutClose(HWAVEOUT) { return MMSYSERR_NOERROR; }
MMRESULT waveOutGetDevCaps(UINT_PTR, LPWAVEOUTCAPSA pwoc, UINT cbwoc)
{
    if (pwoc && cbwoc) memset(pwoc, 0, cbwoc < sizeof(WAVEOUTCAPSA) ? cbwoc : sizeof(WAVEOUTCAPSA));
    return MMSYSERR_NOERROR;
}

void ExitProcess(UINT uExitCode) { exit((int)uExitCode); }
BOOL TerminateProcess(HANDLE, UINT uExitCode) { _Exit((int)uExitCode); }

int MulDiv(int nNumber, int nNumerator, int nDenominator)
{
    if (nDenominator == 0) return 0;
    int64_t r = (int64_t)nNumber * (int64_t)nNumerator;
    if (nDenominator > 0) r += nDenominator / 2; else r -= (-nDenominator) / 2;
    return (int)(r / nDenominator);
}

BOOL SetProcessDpiAwarenessContext(HANDLE) { return TRUE; }

BOOL InflateRect(LPRECT lprc, int dx, int dy)
{
    if (!lprc) return FALSE;
    lprc->left -= dx; lprc->right += dx;
    lprc->top -= dy; lprc->bottom += dy;
    return TRUE;
}

DWORD GetWindowThreadProcessId(HWND, LPDWORD lpdwProcessId)
{
    if (lpdwProcessId) *lpdwProcessId = (DWORD)getpid();
    return GetCurrentThreadId();
}

BOOL BringWindowToTop(HWND hWnd)
{
    if (hWnd) SDL_RaiseWindow(hWnd);
    return TRUE;
}

BOOL MessageBeep(UINT) { return TRUE; }

HKL GetKeyboardLayout(DWORD) { return (HKL)(intptr_t)1; }

/* ================= keyboard mapping ================= */

static UINT vk_from_scancode(SDL_Scancode sc)
{
    if (sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_Z) return (UINT)('A' + (sc - SDL_SCANCODE_A));
    if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_9) return (UINT)('1' + (sc - SDL_SCANCODE_1));
    if (sc == SDL_SCANCODE_0) return '0';
    if (sc >= SDL_SCANCODE_F1 && sc <= SDL_SCANCODE_F12) return (UINT)(VK_F1 + (sc - SDL_SCANCODE_F1));
    if (sc >= SDL_SCANCODE_KP_0 && sc <= SDL_SCANCODE_KP_9) return (UINT)(VK_NUMPAD0 + (sc - SDL_SCANCODE_KP_0));
    switch (sc) {
    case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: return VK_RETURN;
    case SDL_SCANCODE_ESCAPE: return VK_ESCAPE;
    case SDL_SCANCODE_BACKSPACE: return VK_BACK;
    case SDL_SCANCODE_TAB: return VK_TAB;
    case SDL_SCANCODE_SPACE: return VK_SPACE;
    case SDL_SCANCODE_MINUS: return VK_OEM_MINUS;
    case SDL_SCANCODE_EQUALS: return VK_OEM_PLUS;
    case SDL_SCANCODE_LEFTBRACKET: return VK_OEM_4;
    case SDL_SCANCODE_RIGHTBRACKET: return VK_OEM_6;
    case SDL_SCANCODE_BACKSLASH: return VK_OEM_5;
    case SDL_SCANCODE_SEMICOLON: return VK_OEM_1;
    case SDL_SCANCODE_APOSTROPHE: return VK_OEM_7;
    case SDL_SCANCODE_GRAVE: return VK_OEM_3;
    case SDL_SCANCODE_COMMA: return VK_OEM_COMMA;
    case SDL_SCANCODE_PERIOD: return VK_OEM_PERIOD;
    case SDL_SCANCODE_SLASH: return VK_OEM_2;
    case SDL_SCANCODE_CAPSLOCK: return VK_CAPITAL;
    case SDL_SCANCODE_F13: return VK_F13;
    case SDL_SCANCODE_F14: return VK_F14;
    case SDL_SCANCODE_F15: return VK_F15;
    case SDL_SCANCODE_F16: return VK_F16;
    case SDL_SCANCODE_F17: return VK_F17;
    case SDL_SCANCODE_F18: return VK_F18;
    case SDL_SCANCODE_F19: return VK_F19;
    case SDL_SCANCODE_F20: return VK_F20;
    case SDL_SCANCODE_F21: return VK_F21;
    case SDL_SCANCODE_F22: return VK_F22;
    case SDL_SCANCODE_F23: return VK_F23;
    case SDL_SCANCODE_F24: return VK_F24;
    case SDL_SCANCODE_PRINTSCREEN: return VK_SNAPSHOT;
    case SDL_SCANCODE_SCROLLLOCK: return VK_SCROLL;
    case SDL_SCANCODE_PAUSE: return VK_PAUSE;
    case SDL_SCANCODE_INSERT: return VK_INSERT;
    case SDL_SCANCODE_HOME: return VK_HOME;
    case SDL_SCANCODE_PAGEUP: return VK_PRIOR;
    case SDL_SCANCODE_DELETE: return VK_DELETE;
    case SDL_SCANCODE_END: return VK_END;
    case SDL_SCANCODE_PAGEDOWN: return VK_NEXT;
    case SDL_SCANCODE_RIGHT: return VK_RIGHT;
    case SDL_SCANCODE_LEFT: return VK_LEFT;
    case SDL_SCANCODE_DOWN: return VK_DOWN;
    case SDL_SCANCODE_UP: return VK_UP;
    case SDL_SCANCODE_NUMLOCKCLEAR: return VK_NUMLOCK;
    case SDL_SCANCODE_KP_DIVIDE: return VK_DIVIDE;
    case SDL_SCANCODE_KP_MULTIPLY: return VK_MULTIPLY;
    case SDL_SCANCODE_KP_MINUS: return VK_SUBTRACT;
    case SDL_SCANCODE_KP_PLUS: return VK_ADD;
    case SDL_SCANCODE_KP_PERIOD: return VK_DECIMAL;
    case SDL_SCANCODE_LCTRL: return VK_LCONTROL;
    case SDL_SCANCODE_RCTRL: return VK_RCONTROL;
    case SDL_SCANCODE_LSHIFT: return VK_LSHIFT;
    case SDL_SCANCODE_RSHIFT: return VK_RSHIFT;
    case SDL_SCANCODE_LALT: return VK_LMENU;
    case SDL_SCANCODE_RALT: return VK_RMENU;
    case SDL_SCANCODE_LGUI: return VK_LWIN;
    case SDL_SCANCODE_RGUI: return VK_RWIN;
    case SDL_SCANCODE_MENU: return VK_APPS;
    default: return 0;
    }
}

static SDL_Scancode scancode_from_vk(UINT vk)
{
    if (vk >= 'A' && vk <= 'Z') return (SDL_Scancode)(SDL_SCANCODE_A + (vk - 'A'));
    if (vk >= '1' && vk <= '9') return (SDL_Scancode)(SDL_SCANCODE_1 + (vk - '1'));
    if (vk == '0') return SDL_SCANCODE_0;
    if (vk >= VK_F1 && vk <= VK_F12) return (SDL_Scancode)(SDL_SCANCODE_F1 + (vk - VK_F1));
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return (SDL_Scancode)(SDL_SCANCODE_KP_0 + (vk - VK_NUMPAD0));
    switch (vk) {
    case VK_RETURN: return SDL_SCANCODE_RETURN;
    case VK_ESCAPE: return SDL_SCANCODE_ESCAPE;
    case VK_BACK: return SDL_SCANCODE_BACKSPACE;
    case VK_TAB: return SDL_SCANCODE_TAB;
    case VK_SPACE: return SDL_SCANCODE_SPACE;
    case VK_OEM_MINUS: return SDL_SCANCODE_MINUS;
    case VK_OEM_PLUS: return SDL_SCANCODE_EQUALS;
    case VK_OEM_4: return SDL_SCANCODE_LEFTBRACKET;
    case VK_OEM_6: return SDL_SCANCODE_RIGHTBRACKET;
    case VK_OEM_5: return SDL_SCANCODE_BACKSLASH;
    case VK_OEM_1: return SDL_SCANCODE_SEMICOLON;
    case VK_OEM_7: return SDL_SCANCODE_APOSTROPHE;
    case VK_OEM_3: return SDL_SCANCODE_GRAVE;
    case VK_OEM_COMMA: return SDL_SCANCODE_COMMA;
    case VK_OEM_PERIOD: return SDL_SCANCODE_PERIOD;
    case VK_OEM_2: return SDL_SCANCODE_SLASH;
    case VK_CAPITAL: return SDL_SCANCODE_CAPSLOCK;
    case VK_SNAPSHOT: return SDL_SCANCODE_PRINTSCREEN;
    case VK_SCROLL: return SDL_SCANCODE_SCROLLLOCK;
    case VK_PAUSE: return SDL_SCANCODE_PAUSE;
    case VK_INSERT: return SDL_SCANCODE_INSERT;
    case VK_HOME: return SDL_SCANCODE_HOME;
    case VK_PRIOR: return SDL_SCANCODE_PAGEUP;
    case VK_DELETE: return SDL_SCANCODE_DELETE;
    case VK_END: return SDL_SCANCODE_END;
    case VK_NEXT: return SDL_SCANCODE_PAGEDOWN;
    case VK_RIGHT: return SDL_SCANCODE_RIGHT;
    case VK_LEFT: return SDL_SCANCODE_LEFT;
    case VK_DOWN: return SDL_SCANCODE_DOWN;
    case VK_UP: return SDL_SCANCODE_UP;
    case VK_NUMLOCK: return SDL_SCANCODE_NUMLOCKCLEAR;
    case VK_DIVIDE: return SDL_SCANCODE_KP_DIVIDE;
    case VK_MULTIPLY: return SDL_SCANCODE_KP_MULTIPLY;
    case VK_SUBTRACT: return SDL_SCANCODE_KP_MINUS;
    case VK_ADD: return SDL_SCANCODE_KP_PLUS;
    case VK_DECIMAL: return SDL_SCANCODE_KP_PERIOD;
    case VK_LCONTROL: return SDL_SCANCODE_LCTRL;
    case VK_RCONTROL: return SDL_SCANCODE_RCTRL;
    case VK_LSHIFT: return SDL_SCANCODE_LSHIFT;
    case VK_RSHIFT: return SDL_SCANCODE_RSHIFT;
    case VK_LMENU: return SDL_SCANCODE_LALT;
    case VK_RMENU: return SDL_SCANCODE_RALT;
    case VK_LWIN: return SDL_SCANCODE_LGUI;
    case VK_RWIN: return SDL_SCANCODE_RGUI;
    case VK_APPS: return SDL_SCANCODE_MENU;
    default: return SDL_SCANCODE_UNKNOWN;
    }
}

/* PC set-1 scancode for MapVirtualKey type 0 (key-name tables). */
static UINT pc_scancode_from_vk(UINT vk)
{
    if (vk >= '1' && vk <= '9') return (UINT)(0x02 + (vk - '1'));
    if (vk == '0') return 0x0B;
    if (vk >= VK_F1 && vk <= VK_F10) return (UINT)(0x3B + (vk - VK_F1));
    switch (vk) {
    case VK_ESCAPE: return 0x01;
    case VK_BACK: return 0x0E;
    case VK_TAB: return 0x0F;
    case VK_OEM_MINUS: return 0x0C;
    case VK_OEM_PLUS: return 0x0D;
    case VK_RETURN: return 0x1C;
    case VK_LCONTROL: return 0x1D;
    case VK_LSHIFT: return 0x2A;
    case VK_RSHIFT: return 0x36;
    case VK_MULTIPLY: return 0x37;
    case VK_LMENU: return 0x38;
    case VK_CAPITAL: return 0x3A;
    case VK_OEM_4: return 0x1A;
    case VK_OEM_6: return 0x1B;
    case VK_OEM_1: return 0x27;
    case VK_OEM_7: return 0x28;
    case VK_OEM_3: return 0x29;
    case VK_OEM_COMMA: return 0x33;
    case VK_OEM_PERIOD: return 0x34;
    case VK_OEM_2: return 0x35;
    case VK_OEM_5: return 0x2B;
    case VK_SPACE: return 0x39;
    case VK_SCROLL: return 0x46;
    case VK_NUMPAD7: return 0x47;
    case VK_NUMPAD8: return 0x48;
    case VK_NUMPAD9: return 0x49;
    case VK_SUBTRACT: return 0x4A;
    case VK_NUMPAD4: return 0x4B;
    case VK_NUMPAD5: return 0x4C;
    case VK_NUMPAD6: return 0x4D;
    case VK_ADD: return 0x4E;
    case VK_NUMPAD1: return 0x4F;
    case VK_NUMPAD2: return 0x50;
    case VK_NUMPAD3: return 0x51;
    case VK_NUMPAD0: return 0x52;
    case VK_DECIMAL: return 0x53;
    case VK_F11: return 0x57;
    case VK_F12: return 0x58;
    case VK_NUMLOCK: return 0x45;
    case VK_RCONTROL: return 0xE01D;
    case VK_DIVIDE: return 0xE035;
    case VK_RMENU: return 0xE038;
    case VK_HOME: return 0xE047;
    case VK_UP: return 0xE048;
    case VK_PRIOR: return 0xE049;
    case VK_LEFT: return 0xE04B;
    case VK_RIGHT: return 0xE04D;
    case VK_END: return 0xE04F;
    case VK_DOWN: return 0xE050;
    case VK_NEXT: return 0xE051;
    case VK_INSERT: return 0xE052;
    case VK_DELETE: return 0xE053;
    case VK_LWIN: return 0xE05B;
    case VK_RWIN: return 0xE05C;
    case VK_APPS: return 0xE05D;
    default:
        if (vk >= 'A' && vk <= 'Z') {
            static const BYTE row1[] = { 0x10,0x11,0x12,0x13,0x14,0x15,0x16,0x17,0x18,0x19 }; /* Q..P */
            static const BYTE row2[] = { 0x1E,0x1F,0x20,0x21,0x22,0x23,0x24,0x25,0x26 };        /* A..L */
            static const BYTE row3[] = { 0x2C,0x2D,0x2E,0x2F,0x30,0x31,0x32 };                    /* Z..M */
            if (vk >= 'Q' && vk <= 'P') return row1[vk - 'Q'];
            if (vk >= 'A' && vk <= 'L') return row2[vk - 'A'];
            if (vk >= 'Z' && vk <= 'M') return row3[vk - 'Z'];
        }
        return 0;
    }
}

static void fill_generic_modifiers(BYTE* st)
{
    if (st[VK_LSHIFT] || st[VK_RSHIFT]) st[VK_SHIFT] |= 0x80;
    if (st[VK_LCONTROL] || st[VK_RCONTROL]) st[VK_CONTROL] |= 0x80;
    if (st[VK_LMENU] || st[VK_RMENU]) st[VK_MENU] |= 0x80;
}

static void pad_fill_keyboard_state(BYTE* st);

BOOL GetKeyboardState(LPBYTE lpKeyState)
{
    if (!lpKeyState) return FALSE;
    /* SDL only refreshes its cached key/button state when events are
     * pumped; Win32 GetKeyboardState is always current. Code that
     * spin-waits on GetAsyncKeyState (menu WaitForMouseRelease)
     * deadlocks without this. */
    SDL_PumpEvents();
    memset(lpKeyState, 0, 256);
    const Uint8* ks = SDL_GetKeyboardState(nullptr);
    if (ks) {
        for (int sc = 1; sc < SDL_NUM_SCANCODES; sc++) {
            if (!ks[sc]) continue;
            UINT vk = vk_from_scancode((SDL_Scancode)sc);
            if (vk) lpKeyState[vk] |= 0x80;
        }
    }
    fill_generic_modifiers(lpKeyState);
    SDL_Keymod mod = SDL_GetModState();
    if (mod & KMOD_CAPS) lpKeyState[VK_CAPITAL] |= 0x01;
    if (mod & KMOD_NUM) lpKeyState[VK_NUMLOCK] |= 0x01;
    int mx = 0, my = 0;
    Uint32 mb = SDL_GetMouseState(&mx, &my);
    if (mb & SDL_BUTTON_LMASK) lpKeyState[VK_LBUTTON] |= 0x80;
    if (mb & SDL_BUTTON_RMASK) lpKeyState[VK_RBUTTON] |= 0x80;
    if (mb & SDL_BUTTON_MMASK) lpKeyState[VK_MBUTTON] |= 0x80;
    if (mb & SDL_BUTTON_X1MASK) lpKeyState[VK_XBUTTON1] |= 0x80;
    if (mb & SDL_BUTTON_X2MASK) lpKeyState[VK_XBUTTON2] |= 0x80;
    pad_fill_keyboard_state(lpKeyState);
    return TRUE;
}

static SHORT key_state_short(UINT vk)
{
    BYTE st[256];
    GetKeyboardState(st);
    BYTE b = (vk < 256) ? st[vk] : 0;
    return (SHORT)((b & 0x80) ? 0x8000 : 0) | (SHORT)(b & 0x01);
}

SHORT GetKeyState(int nVirtKey) { return key_state_short((UINT)nVirtKey); }
SHORT GetAsyncKeyState(int vKey) { return key_state_short((UINT)vKey); }

static int vk_to_char(UINT vk, bool shift, bool caps)
{
    if (vk >= 'A' && vk <= 'Z') {
        bool upper = shift != caps;
        return upper ? (int)vk : (int)(vk + 32);
    }
    if (vk >= '1' && vk <= '9') return shift ? "!@#$%^&*("[vk - '1'] : (int)vk;
    if (vk == '0') return shift ? ')' : '0';
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return '0' + (int)(vk - VK_NUMPAD0);
    switch (vk) {
    case VK_SPACE: return ' ';
    case VK_OEM_MINUS: return shift ? '_' : '-';
    case VK_OEM_PLUS: return shift ? '+' : '=';
    case VK_OEM_4: return shift ? '{' : '[';
    case VK_OEM_6: return shift ? '}' : ']';
    case VK_OEM_5: return shift ? '|' : '\\';
    case VK_OEM_1: return shift ? ':' : ';';
    case VK_OEM_7: return shift ? '"' : '\'';
    case VK_OEM_3: return shift ? '~' : '`';
    case VK_OEM_COMMA: return shift ? '<' : ',';
    case VK_OEM_PERIOD: return shift ? '>' : '.';
    case VK_OEM_2: return shift ? '?' : '/';
    case VK_RETURN: return '\r';
    case VK_TAB: return '\t';
    case VK_ADD: return '+';
    case VK_SUBTRACT: return '-';
    case VK_MULTIPLY: return '*';
    case VK_DIVIDE: return '/';
    case VK_DECIMAL: return '.';
    default: return 0;
    }
}

int ToUnicodeEx(UINT wVirtKey, UINT, const BYTE* lpKeyState, LPWSTR pwszBuff, int cchBuff, UINT, HKL)
{
    if (!pwszBuff || cchBuff < 2) return 0;
    bool hasState = lpKeyState != nullptr;
    bool shift = hasState && (lpKeyState[VK_SHIFT] & 0x80);
    bool caps = hasState && (lpKeyState[VK_CAPITAL] & 0x01);
    int ch = vk_to_char(wVirtKey, shift, caps);
    if (!ch) { pwszBuff[0] = 0; return 0; }
    pwszBuff[0] = (wchar_t)ch;
    pwszBuff[1] = 0;
    return 1;
}

UINT MapVirtualKeyA(UINT uCode, UINT uMapType)
{
    /* Type 0 callers use the result as an index into 256-entry
     * key-name tables (by set-1 scancode). Extended keys come back
     * from pc_scancode_from_vk() as 0xE0xx - mask to the low byte
     * or the index lands kilometers out of bounds (garbage strings
     * in the options screen for arrow-key bindings). */
    if (uMapType == 0) return pc_scancode_from_vk(uCode) & 0xFF;
    if (uMapType == 1) {
        /* uCode is a PC set-1 scancode (best effort reverse). */
        for (int vk = 1; vk < 256; vk++)
            if (pc_scancode_from_vk((UINT)vk) == uCode) return (UINT)vk;
        return 0;
    }
    if (uMapType == 2) {
        int ch = vk_to_char(uCode, false, false);
        return ch ? (UINT)ch : 0;
    }
    return 0;
}

/* ================= cursor ================= */

static void client_origin(HWND hWnd, int& cx, int& cy);

/* Virtual cursor (logical client coords) driven by SDL relative
 * deltas. The engine recenters the cursor every frame in gameplay;
 * absolute positions after such warps are unreliable under XWayland
 * (landing inaccuracy + event coalescing ate a frame of movement on
 * every recenter, and the poll path kept seeing a constant offset),
 * while xrel/yrel always carry the true hand movement. */
static int g_virtX = 0, g_virtY = 0;
static bool g_virtInit = false;
/* SDL relative mouse mode (gameplay, toggled by ClipCursor): no
 * warps, no warp echoes - xrel/yrel are pure hand deltas. This is
 * the only reliable pointing mode under XWayland, where warps can
 * be ineffective and their echoes arrive duplicated with stale
 * deltas that no absolute-position check can tell apart. */
static bool g_relMouse = false;
/* Motion events to discard right after engaging relative mode
 * (the grab warp can surface as a bogus large delta under XWayland). */
static int g_relSkip = 0;
static int g_warpX = -1, g_warpY = -1;      /* pending warp target (window-relative phys) */

BOOL GetCursorPos(POINT* lpPoint)
{
    if (!lpPoint) return FALSE;
    SDL_PumpEvents();
    if (g_virtInit && g_mainWindow) {
        int wx = 0, wy = 0;
        client_origin(g_mainWindow, wx, wy);
        int x = g_virtX, y = g_virtY;
        logical_to_phys(x, y);
        lpPoint->x = x + wx;
        lpPoint->y = y + wy;
        return TRUE;
    }
    int x = 0, y = 0;
    SDL_GetGlobalMouseState(&x, &y);
    lpPoint->x = x; lpPoint->y = y;
    return TRUE;
}

BOOL SetCursorPos(int X, int Y)
{
    if (!g_mainWindow) return FALSE;
    int wx = 0, wy = 0;
    client_origin(g_mainWindow, wx, wy);
    if (g_relMouse) {
        /* Relative mode: SDL owns the physical cursor (pinned at
         * center, no warp events exist). Just move the virtual
         * cursor to the requested client position. */
        int vx = X - wx, vy = Y - wy;
        phys_to_logical(vx, vy);
        g_virtX = vx; g_virtY = vy;
        g_virtInit = true;
        g_warpX = g_warpY = -1;
        return TRUE;
    }
    g_warpX = X - wx;
    g_warpY = Y - wy;
    /* The motion event generated by this warp is discarded by the
     * pump (pending-warp flag above): subtracting an estimated jump
     * proved unreliable under XWayland (position queries can be in
     * screen coords while unfocused), leaking a camera slam. */
    /* Virtual cursor jumps to the warp target immediately. */
    {
        int vx = g_warpX, vy = g_warpY;
        phys_to_logical(vx, vy);
        g_virtX = vx; g_virtY = vy;
        g_virtInit = true;
    }
    SDL_WarpMouseInWindow(g_mainWindow, g_warpX, g_warpY);
    return TRUE;
}

int ShowCursor(BOOL bShow)
{
    int prev = g_cursorCount;
    g_cursorCount += bShow ? 1 : -1;
    SDL_ShowCursor(g_cursorCount >= 0 ? SDL_TRUE : SDL_FALSE);
    return prev;
}

static HCURSOR g_arrowCursor = nullptr;
HCURSOR LoadCursorA(HINSTANCE, LPCSTR) { return (HCURSOR)(intptr_t)1; }
HCURSOR SetCursor(HCURSOR)
{
    if (!g_arrowCursor)
        g_arrowCursor = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_ARROW);
    SDL_SetCursor(g_arrowCursor);
    return (HCURSOR)(intptr_t)1;
}

BOOL ClipCursor(const RECT* lpRect)
{
    /* The engine clips during gameplay and unclips in menus - map
     * that to SDL relative mouse mode (see g_relMouse). */
    if (!g_mainWindow) return TRUE;
    if (lpRect) {
        if (!g_relMouse) {
            SDL_SetRelativeMouseMode(SDL_TRUE);
            g_relMouse = SDL_GetRelativeMouseMode() == SDL_TRUE;
            if (g_relMouse) { g_virtInit = false; g_relSkip = 2; }
        }
    } else {
        if (g_relMouse) {
            SDL_SetRelativeMouseMode(SDL_FALSE);
            g_relMouse = false;
            g_virtInit = false;
            g_warpX = g_warpY = -1;
        }
    }
    return TRUE;
}

BOOL RegisterRawInputDevices(const RAWINPUTDEVICE*, UINT, UINT) { return FALSE; }
UINT GetRawInputData(HRAWINPUT, UINT, LPVOID, PUINT, UINT) { return 0; }

/* ================= window / messages ================= */

BOOL RegisterClassA(const WNDCLASS* lpWndClass)
{
    if (!lpWndClass) return FALSE;
    g_wndproc = lpWndClass->lpfnWndProc;
    return TRUE;
}

BOOL RegisterClassExA(const WNDCLASSEX* lpWndClass) { return RegisterClassA(lpWndClass); }

HWND CreateWindowExA(DWORD, LPCSTR lpClassName, LPCSTR lpWindowName,
                     DWORD dwStyle, int X, int Y, int nWidth, int nHeight,
                     HWND, HMENU, HINSTANCE, LPVOID)
{
    const char* title = lpWindowName ? lpWindowName : (lpClassName ? lpClassName : "Carnivores CE");
    int x = (X == CW_USEDEFAULT) ? SDL_WINDOWPOS_CENTERED : X;
    int y = (Y == CW_USEDEFAULT) ? SDL_WINDOWPOS_CENTERED : Y;
    int w = nWidth > 0 ? nWidth : 1024;
    int h = nHeight > 0 ? nHeight : 768;
    Uint32 flags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE;
    if (dwStyle & WS_VISIBLE) flags |= SDL_WINDOW_SHOWN;
    g_mainWindow = SDL_CreateWindow(title, x, y, w, h, flags);
    if (!g_mainWindow) {
        /* KMSDRM (handhelds) can reject centered and/or oversized
         * windows (1024x768 logical on a 640x480 panel): retry
         * uncentered and clamped to the display, then without the
         * OpenGL flag (the launcher menu presents via surfaces
         * and needs no GL window; the engine reports context
         * failures separately if GL truly is unavailable). */
        fprintf(stderr, "[SHIM] CreateWindow failed (%s); retrying uncentered/clamped\n", SDL_GetError());
        SDL_ClearError();
        int dw = w, dh = h;
        SDL_DisplayMode dm;
        if (SDL_GetCurrentDisplayMode(0, &dm) == 0 && dm.w > 0 && dm.h > 0) {
            if (dw > dm.w) dw = dm.w;
            if (dh > dm.h) dh = dm.h;
        }
        g_mainWindow = SDL_CreateWindow(title, SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, dw, dh, flags);
        if (!g_mainWindow) {
            fprintf(stderr, "[SHIM] CreateWindow retry failed (%s); retrying without OpenGL\n", SDL_GetError());
            SDL_ClearError();
            g_mainWindow = SDL_CreateWindow(title, SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, dw, dh, flags & ~SDL_WINDOW_OPENGL);
        }
        if (g_mainWindow)
            fprintf(stderr, "[SHIM] CreateWindow fallback ok (%dx%d)\n", dw, dh);
        else
            fprintf(stderr, "[SHIM] CreateWindow failed again: %s\n", SDL_GetError());
    }
    return g_mainWindow;
}

HWND CreateWindowA(LPCSTR lpClassName, LPCSTR lpWindowName,
                   DWORD dwStyle, int X, int Y, int nWidth, int nHeight,
                   HWND hWndParent, HMENU hMenu, HINSTANCE hInstance, LPVOID lpParam)
{
    return CreateWindowExA(0, lpClassName, lpWindowName, dwStyle, X, Y, nWidth, nHeight,
                           hWndParent, hMenu, hInstance, lpParam);
}

BOOL DestroyWindow(HWND hWnd)
{
    if (hWnd == g_mainWindow) {
        /* Win32 DestroyWindow synchronously sends WM_DESTROY (the
         * engine's handler posts WM_QUIT, which ends its message
         * loop - without this the Linux build spins forever after
         * the hunt-exit shutdown path destroys the window). */
        if (g_wndproc) g_wndproc(hWnd, WM_DESTROY, 0, 0);
        SDL_DestroyWindow(g_mainWindow);
        g_mainWindow = nullptr;
    }
    return TRUE;
}

BOOL ShowWindow(HWND hWnd, int nCmdShow)
{
    if (!hWnd) return FALSE;
    if (nCmdShow == SW_HIDE) SDL_HideWindow(hWnd);
    else { SDL_ShowWindow(hWnd); SDL_RaiseWindow(hWnd); }
    return TRUE;
}

BOOL UpdateWindow(HWND hWnd)
{
    if (hWnd) SDL_UpdateWindowSurface(hWnd);
    return TRUE;
}

BOOL SetWindowPos(HWND hWnd, HWND, int X, int Y, int cx, int cy, UINT uFlags)
{
    if (!hWnd) return FALSE;
    /* In fullscreen the window geometry is owned by the display
     * mode: move/resize requests (mode switches on restart, the
     * loading-splash shrink/restore) must be ignored or X11/Wayland
     * compositors reconfigure the window and can kill the process. */
    Uint32 flags = SDL_GetWindowFlags(hWnd);
    bool fullscreen = (flags & SDL_WINDOW_FULLSCREEN) || (flags & SDL_WINDOW_FULLSCREEN_DESKTOP);
    if (!fullscreen) {
        if (!(uFlags & SWP_NOMOVE)) SDL_SetWindowPosition(hWnd, X, Y);
        if (!(uFlags & SWP_NOSIZE) && cx > 0 && cy > 0) SDL_SetWindowSize(hWnd, cx, cy);
    }
    if (uFlags & SWP_SHOWWINDOW) { SDL_ShowWindow(hWnd); SDL_RaiseWindow(hWnd); }
    return TRUE;
}

BOOL GetWindowRect(HWND hWnd, LPRECT lpRect)
{
    if (!hWnd || !lpRect) return FALSE;
    int x = 0, y = 0, w = 0, h = 0;
    SDL_GetWindowPosition(hWnd, &x, &y);
    SDL_GetWindowSize(hWnd, &w, &h);
    lpRect->left = x; lpRect->top = y; lpRect->right = x + w; lpRect->bottom = y + h;
    return TRUE;
}

BOOL GetClientRect(HWND hWnd, LPRECT lpRect)
{
    if (!hWnd || !lpRect) return FALSE;
    int w = 0, h = 0;
    SDL_GetWindowSize(hWnd, &w, &h);
    lpRect->left = 0; lpRect->top = 0; lpRect->right = w; lpRect->bottom = h;
    return TRUE;
}

static void client_origin(HWND hWnd, int& cx, int& cy)
{
    /* On X11/XWayland SDL_GetWindowPosition already returns the
     * client-area top-left in display coordinates (the WM frame is a
     * separate window); adding SDL_GetWindowBordersSize here would
     * double-count the decorations and shift hit-testing. */
    SDL_GetWindowPosition(hWnd, &cx, &cy);
}

BOOL ClientToScreen(HWND hWnd, POINT* lpPoint)
{
    if (!hWnd || !lpPoint) return FALSE;
    int x = 0, y = 0;
    client_origin(hWnd, x, y);
    logical_to_phys(lpPoint->x, lpPoint->y);
    lpPoint->x += x; lpPoint->y += y;
    return TRUE;
}

BOOL ScreenToClient(HWND hWnd, POINT* lpPoint)
{
    if (!hWnd || !lpPoint) return FALSE;
    int x = 0, y = 0;
    client_origin(hWnd, x, y);
    lpPoint->x -= x; lpPoint->y -= y;
    phys_to_logical(lpPoint->x, lpPoint->y);
    return TRUE;
}

BOOL SetFocus(HWND hWnd)
{
    if (hWnd) SDL_SetWindowInputFocus(hWnd);
    return hWnd;
}

BOOL EnableWindow(HWND, BOOL) { return TRUE; }
BOOL IsWindow(HWND hWnd) { return hWnd != nullptr && hWnd == g_mainWindow; }

int GetSystemMetrics(int nIndex)
{
    SDL_DisplayMode dm;
    int dw = 1024, dh = 768;
    if (SDL_GetCurrentDisplayMode(0, &dm) == 0) { dw = dm.w; dh = dm.h; }
    switch (nIndex) {
    case SM_CXSCREEN: case SM_CXFULLSCREEN: return dw;
    case SM_CYSCREEN: case SM_CYFULLSCREEN: return dh;
    default: return 0;
    }
}

LONG ChangeDisplaySettingsA(DEVMODEA*, DWORD) { return DISP_CHANGE_SUCCESSFUL; }

HWND GetActiveWindow(void)
{
    HWND result = nullptr;
    if (g_mainWindow) {
        Uint32 flags = SDL_GetWindowFlags(g_mainWindow);
        if (flags & SDL_WINDOW_INPUT_FOCUS) result = g_mainWindow;
        /* XWayland/WSLg may not report input focus promptly for synthetic
         * activation; mouse focus over the (raised) game window is a good
         * enough proxy for the menu/engine focus checks. */
        else if (SDL_GetKeyboardFocus() == g_mainWindow) result = g_mainWindow;
        else if (flags & SDL_WINDOW_MOUSE_FOCUS) result = g_mainWindow;
        /* Fullscreen single-window apps (handheld KMSDRM) may not
         * report focus flags; the fullscreen window owns input. */
        else if (flags & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_FULLSCREEN_DESKTOP)) result = g_mainWindow;
        /* These are single-window apps: if we have a window at all,
         * treat it as active (menu input gating depends on it,
         * and some drivers never report focus flags). */
        else result = g_mainWindow;
    }
    return result;
}

HWND GetForegroundWindow(void) { return g_mainWindow; }

BOOL SetForegroundWindow(HWND hWnd)
{
    if (hWnd) { SDL_RaiseWindow(hWnd); SDL_SetWindowInputFocus(hWnd); }
    return TRUE;
}

BOOL AttachThreadInput(DWORD, DWORD, BOOL) { return TRUE; }

static void push_msg(UINT message, WPARAM wParam, LPARAM lParam, int x = 0, int y = 0)
{
    MSG m;
    memset(&m, 0, sizeof(m));
    m.hwnd = g_mainWindow;
    m.message = message;
    m.wParam = wParam;
    m.lParam = lParam;
    m.time = timeGetTime();
    m.pt.x = x; m.pt.y = y;
    g_queue.push_back(m);
}

static LPARAM make_mouse_lparam(int x, int y)
{
    return MAKELPARAM((WORD)(short)x, (WORD)(short)y);
}

static std::map<UINT_PTR, Uint64> g_timers;

/* Fallback when the scancode is unknown (synthetic events, exotic
 * layouts): map the keysym directly for the common keys. */
static UINT vk_from_keysym(SDL_Keycode sym)
{
    switch (sym) {
    case SDLK_TAB: return VK_TAB;
    case SDLK_ESCAPE: return VK_ESCAPE;
    case SDLK_RETURN: return VK_RETURN;
    case SDLK_KP_ENTER: return VK_RETURN;
    case SDLK_SPACE: return VK_SPACE;
    case SDLK_BACKSPACE: return VK_BACK;
    case SDLK_LEFT: return VK_LEFT;
    case SDLK_RIGHT: return VK_RIGHT;
    case SDLK_UP: return VK_UP;
    case SDLK_DOWN: return VK_DOWN;
    case SDLK_F1: return VK_F1;
    case SDLK_F2: return VK_F2;
    case SDLK_F3: return VK_F3;
    case SDLK_F4: return VK_F4;
    case SDLK_F5: return VK_F5;
    case SDLK_F6: return VK_F6;
    case SDLK_F7: return VK_F7;
    case SDLK_F8: return VK_F8;
    case SDLK_F9: return VK_F9;
    case SDLK_F10: return VK_F10;
    case SDLK_F11: return VK_F11;
    case SDLK_F12: return VK_F12;
    default: break;
    }
    if (sym >= SDLK_a && sym <= SDLK_z) return (UINT)(sym - SDLK_a + 'A');
    if (sym >= SDLK_0 && sym <= SDLK_9) return (UINT)sym;
    return 0;
}

/* ================= gamepad (handheld controls) =================
 * The target device has no keyboard/mouse. A controller drives
 * the same Win32 surfaces the code already polls/messages:
 *  - menus (unclipped): sticks/dpad move the virtual cursor,
 *    A = left click, B = right click, X toggles the on-screen
 *    keyboard (typed characters arrive as WM_KEYDOWN/WM_CHAR).
 *  - gameplay (ClipCursor/relative engaged): right stick and
 *    dpad look (virtual mouse deltas), left stick = WASD with
 *    Shift at full tilt, RT = fire, LT = show/aim (RMB keys),
 *    A = jump, B = crouch, X = call (Alt), Y = binoculars,
 *    LB/RB = cycle weapons, Start = Esc, Select = map.
 *    Dialog confirmations reuse Return ('Y' handler accepts it),
 *    'N' for cancel, and 'R' for restart only shortly after Esc. */
static SDL_GameController* g_pad = nullptr;
static SDL_Joystick* g_joy = nullptr; // fallback when no controller mapping matches
static float g_axLX = 0, g_axLY = 0, g_axRX = 0, g_axRY = 0, g_axLT = 0, g_axRT = 0;
static bool g_btn[16] = { false };
static bool g_btnPrev[16] = { false };
static Uint32 g_lastPadMs = 0;
static Uint32 g_lastEscMs = 0;
static int g_weaponCycle = 1;
static bool g_kbActive = false;
static int g_kbRow = 0, g_kbCol = 0;
static bool g_kbPrevDir[4] = { false, false, false, false };
static float g_trigBase[2] = { 1.f, 1.f };
static bool g_trigCalDone = false;
static int g_trigCalFrames = 0;

static void pad_open_first()
{
    int n = SDL_NumJoysticks();
    for (int i = 0; i < n; i++) {
        if (!SDL_IsGameController(i)) continue;
        g_pad = SDL_GameControllerOpen(i);
        if (g_pad) {
            fprintf(stderr, "[PAD] controller: %s\n", SDL_GameControllerName(g_pad));
            return;
        }
    }
    // No mapped controller (handheld pads often lack one): fall
    // back to the raw joystick with evdev-standard button order
    // (SOUTH, EAST, WEST, NORTH, LB, RB, BACK, START, L3, R3,
    // GUIDE, DPAD_UP/DOWN/LEFT/RIGHT == controller enum order).
    if (!g_joy && n > 0) {
        g_joy = SDL_JoystickOpen(0);
        if (g_joy)
            fprintf(stderr, "[PAD] joystick (fallback): %s\n", SDL_JoystickName(g_joy));
    }
}

static float pad_dead(float v)
{
    float a = fabsf(v);
    if (a < 0.18f) return 0.f;
    float m = (a - 0.18f) / 0.82f;
    return v < 0 ? -m : m;
}

static float pad_trigger_norm(int v, int idx)
{
    float t = (v + 32768.f) / 65535.f;
    if (t < 0.f) t = 0.f;
    if (t > 1.f) t = 1.f;
    if (!g_trigCalDone) {
        if (t < g_trigBase[idx]) g_trigBase[idx] = t;
        float span = 1.f - g_trigBase[idx];
        t = span > 0.001f ? (t - g_trigBase[idx]) / span : 0.f;
        if (t < 0.f) t = 0.f;
        if (t > 1.f) t = 1.f;
    }
    return t;
}

static void pad_refresh()
{
    if (!g_pad && !g_joy) return;
    auto clampf = [](float f) -> float {
        if (f < -1.f) f = -1.f;
        if (f > 1.f) f = 1.f;
        return f;
    };
    if (g_pad) {
        auto axis = [&](SDL_GameControllerAxis a) -> float {
            return clampf(SDL_GameControllerGetAxis(g_pad, a) / 32768.f);
        };
        g_axLX = axis(SDL_CONTROLLER_AXIS_LEFTX);
        g_axLY = axis(SDL_CONTROLLER_AXIS_LEFTY);
        g_axRX = axis(SDL_CONTROLLER_AXIS_RIGHTX);
        g_axRY = axis(SDL_CONTROLLER_AXIS_RIGHTY);
        g_axLT = pad_trigger_norm(SDL_GameControllerGetAxis(g_pad, SDL_CONTROLLER_AXIS_TRIGGERLEFT), 0);
        g_axRT = pad_trigger_norm(SDL_GameControllerGetAxis(g_pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT), 1);
        for (int i = 0; i < 15; i++)
            g_btn[i] = SDL_GameControllerGetButton(g_pad, (SDL_GameControllerButton)i) != 0;
    } else {
        auto jaxis = [&](int a) -> float {
            return clampf(SDL_JoystickGetAxis(g_joy, a) / 32768.f);
        };
        int nax = SDL_JoystickNumAxes(g_joy);
        g_axLX = nax > 0 ? jaxis(0) : 0.f;
        g_axLY = nax > 1 ? jaxis(1) : 0.f;
        g_axRX = nax > 2 ? jaxis(2) : 0.f;
        g_axRY = nax > 3 ? jaxis(3) : 0.f;
        g_axLT = nax > 4 ? pad_trigger_norm(SDL_JoystickGetAxis(g_joy, 4), 0) : 0.f;
        g_axRT = nax > 5 ? pad_trigger_norm(SDL_JoystickGetAxis(g_joy, 5), 1) : 0.f;
        int nb = SDL_JoystickNumButtons(g_joy);
        for (int i = 0; i < 15; i++)
            g_btn[i] = i < nb && SDL_JoystickGetButton(g_joy, i) != 0;
    }
    if (!g_trigCalDone && ++g_trigCalFrames > 120) g_trigCalDone = true;
}

static bool pad_pressed(int b) { return g_btn[b] && !g_btnPrev[b]; }
static bool pad_released(int b) { return !g_btn[b] && g_btnPrev[b]; }

static void pad_key_msg(UINT vk, bool down)
{
    push_msg(down ? WM_KEYDOWN : WM_KEYUP, vk, MAKELPARAM(1, 0));
}

static const char* g_kbRows[4] = { "1234567890", "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM" };
static int kb_row_len(int r) { return r < 4 ? (int)strlen(g_kbRows[r]) : 4; }

static void kb_activate()
{
    if (g_kbRow < 4) {
        const char* row = g_kbRows[g_kbRow];
        if (g_kbCol >= (int)strlen(row)) return;
        char ch = row[g_kbCol];
        UINT vk = (ch >= 'a' && ch <= 'z') ? (UINT)(ch - 'a' + 'A') : (UINT)(unsigned char)ch;
        pad_key_msg(vk, true);
        push_msg(WM_CHAR, (WPARAM)(unsigned char)ch, 0);
        pad_key_msg(vk, false);
        return;
    }
    if (g_kbCol <= 4) { // SPACE (cols 0..4 of the action row span)
        pad_key_msg(VK_SPACE, true);
        push_msg(WM_CHAR, (WPARAM)' ', 0);
        pad_key_msg(VK_SPACE, false);
    } else if (g_kbCol <= 6) { // DEL
        pad_key_msg(VK_BACK, true);
        push_msg(WM_CHAR, 8, 0);
        pad_key_msg(VK_BACK, false);
    } else if (g_kbCol <= 8) { // ENTER
        pad_key_msg(VK_RETURN, true);
        pad_key_msg(VK_RETURN, false);
    } else { // EXIT
        g_kbActive = false;
    }
}

static void pad_keyboard()
{
    bool dir[4];
    dir[0] = g_btn[SDL_CONTROLLER_BUTTON_DPAD_UP] || g_axLY < -0.6f;
    dir[1] = g_btn[SDL_CONTROLLER_BUTTON_DPAD_DOWN] || g_axLY > 0.6f;
    dir[2] = g_btn[SDL_CONTROLLER_BUTTON_DPAD_LEFT] || g_axLX < -0.6f;
    dir[3] = g_btn[SDL_CONTROLLER_BUTTON_DPAD_RIGHT] || g_axLX > 0.6f;
    static Uint32 lastNav = 0;
    Uint32 now = SDL_GetTicks();
    int mv = -1;
    for (int i = 0; i < 4; i++)
        if (dir[i] && (!g_kbPrevDir[i] || now - lastNav > 170)) { mv = i; break; }
    for (int i = 0; i < 4; i++) g_kbPrevDir[i] = dir[i];
    if (mv >= 0) {
        lastNav = now;
        if (mv == 0) g_kbRow = (g_kbRow + 4) % 5;
        else if (mv == 1) g_kbRow = (g_kbRow + 1) % 5;
        else if (mv == 2) g_kbCol = (g_kbCol + kb_row_len(g_kbRow) - 1) % kb_row_len(g_kbRow);
        else g_kbCol = (g_kbCol + 1) % kb_row_len(g_kbRow);
        if (g_kbCol >= kb_row_len(g_kbRow)) g_kbCol = kb_row_len(g_kbRow) - 1;
    }
    if (pad_pressed(SDL_CONTROLLER_BUTTON_A)) kb_activate();
    if (pad_pressed(SDL_CONTROLLER_BUTTON_B)) {
        pad_key_msg(VK_BACK, true);
        push_msg(WM_CHAR, 8, 0);
        pad_key_msg(VK_BACK, false);
    }
}

static void poll_gamepad()
{
    if (!g_pad && !g_joy) {
        static Uint32 lastTry = 0;
        Uint32 now0 = SDL_GetTicks();
        if (now0 - lastTry > 2000) { lastTry = now0; pad_open_first(); }
        if (!g_pad && !g_joy) return;
    }
    pad_refresh();
    Uint32 now = SDL_GetTicks();
    float dt = g_lastPadMs ? (now - g_lastPadMs) / 1000.f : 0.016f;
    if (dt > 0.1f) dt = 0.1f;
    g_lastPadMs = now;
    const bool gameplay = g_relMouse;

    // PortMaster-standard quit chord: Start+Select together
    // closes the app gracefully (WM_QUIT through the message loop).
    {
        static bool quitLatched = false;
        bool chord = g_btn[SDL_CONTROLLER_BUTTON_START] && g_btn[SDL_CONTROLLER_BUTTON_BACK];
        if (chord && !quitLatched) {
            quitLatched = true;
            fprintf(stderr, "[PAD] quit chord (Start+Select)\n");
            push_msg(WM_QUIT, 0, 0);
        }
        if (!chord) quitLatched = false;
    }

    if (!gameplay && pad_pressed(SDL_CONTROLLER_BUTTON_X)) g_kbActive = !g_kbActive;

    if (g_kbActive && !gameplay) {
        pad_keyboard();
    } else if (gameplay) {
        float dx = pad_dead(g_axRX) * 1500.f * dt;
        float dy = pad_dead(g_axRY) * 1500.f * dt;
        if (g_btn[SDL_CONTROLLER_BUTTON_DPAD_LEFT]) dx -= 1100.f * dt;
        if (g_btn[SDL_CONTROLLER_BUTTON_DPAD_RIGHT]) dx += 1100.f * dt;
        if (g_btn[SDL_CONTROLLER_BUTTON_DPAD_UP]) dy -= 1100.f * dt;
        if (g_btn[SDL_CONTROLLER_BUTTON_DPAD_DOWN]) dy += 1100.f * dt;
        if (dx != 0.f || dy != 0.f) {
            if (!g_virtInit) {
                g_virtX = g_logW ? g_logW / 2 : 512;
                g_virtY = g_logH ? g_logH / 2 : 384;
                g_virtInit = true;
            }
            g_virtX += (int)dx;
            g_virtY += (int)dy;
            int maxX = g_logW ? g_logW - 1 : 8191;
            int maxY = g_logH ? g_logH - 1 : 8191;
            if (g_virtX < 0) g_virtX = 0;
            if (g_virtY < 0) g_virtY = 0;
            if (g_virtX > maxX) g_virtX = maxX;
            if (g_virtY > maxY) g_virtY = maxY;
            push_msg(WM_MOUSEMOVE, 0, make_mouse_lparam(g_virtX, g_virtY), g_virtX, g_virtY);
        }
        if (pad_pressed(SDL_CONTROLLER_BUTTON_START)) { pad_key_msg(VK_ESCAPE, true); g_lastEscMs = now; }
        if (pad_released(SDL_CONTROLLER_BUTTON_START)) pad_key_msg(VK_ESCAPE, false);
        if (pad_pressed(SDL_CONTROLLER_BUTTON_BACK)) pad_key_msg(VK_TAB, true);
        if (pad_released(SDL_CONTROLLER_BUTTON_BACK)) pad_key_msg(VK_TAB, false);
        if (pad_pressed(SDL_CONTROLLER_BUTTON_A)) pad_key_msg(VK_RETURN, true);
        if (pad_released(SDL_CONTROLLER_BUTTON_A)) pad_key_msg(VK_RETURN, false);
        if (pad_pressed(SDL_CONTROLLER_BUTTON_B)) pad_key_msg('N', true);
        if (pad_released(SDL_CONTROLLER_BUTTON_B)) pad_key_msg('N', false);
        if (pad_pressed(SDL_CONTROLLER_BUTTON_Y) && now - g_lastEscMs < 10000) pad_key_msg('R', true);
        if (pad_released(SDL_CONTROLLER_BUTTON_Y)) pad_key_msg('R', false);
        if (pad_pressed(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)) { g_weaponCycle = g_weaponCycle % 6 + 1; pad_key_msg((UINT)('0' + g_weaponCycle), true); }
        if (pad_released(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)) pad_key_msg((UINT)('0' + g_weaponCycle), false);
        if (pad_pressed(SDL_CONTROLLER_BUTTON_LEFTSHOULDER)) { g_weaponCycle = (g_weaponCycle + 4) % 6 + 1; pad_key_msg((UINT)('0' + g_weaponCycle), true); }
        if (pad_released(SDL_CONTROLLER_BUTTON_LEFTSHOULDER)) pad_key_msg((UINT)('0' + g_weaponCycle), false);
    } else {
        /* Menu mode: sticks/dpad navigate discretely via arrow
         * VK polls (pad_fill_keyboard_state) and the menu warps
         * the cursor onto the neighbouring item - no free cursor
         * velocity here, it would fight the discrete navigation.
         * (The virtual cursor still tracks SetCursorPos warps
         * from the menu's own navigation.) */
        (void)dt;
        if (pad_pressed(SDL_CONTROLLER_BUTTON_A))
            push_msg(WM_LBUTTONDOWN, MK_LBUTTON, make_mouse_lparam(g_virtX, g_virtY), g_virtX, g_virtY);
        if (pad_released(SDL_CONTROLLER_BUTTON_A))
            push_msg(WM_LBUTTONUP, 0, make_mouse_lparam(g_virtX, g_virtY), g_virtX, g_virtY);
        if (pad_pressed(SDL_CONTROLLER_BUTTON_B))
            push_msg(WM_RBUTTONDOWN, MK_RBUTTON, make_mouse_lparam(g_virtX, g_virtY), g_virtX, g_virtY);
        if (pad_released(SDL_CONTROLLER_BUTTON_B))
            push_msg(WM_RBUTTONUP, 0, make_mouse_lparam(g_virtX, g_virtY), g_virtX, g_virtY);
    }
    // One-time diagnostics: which physical buttons/axes arrive
    // (helps map pads whose indices differ from the SDL standard).
    {
        static bool loggedBtn[15] = { false };
        for (int i = 0; i < 15; i++)
            if (g_btn[i] && !g_btnPrev[i] && !loggedBtn[i]) {
                loggedBtn[i] = true;
                fprintf(stderr, "[PAD] button %d pressed\n", i);
            }
        static bool loggedAx = false;
        if (!loggedAx && (fabsf(g_axLX) > 0.5f || fabsf(g_axLY) > 0.5f ||
                          fabsf(g_axRX) > 0.5f || fabsf(g_axRY) > 0.5f)) {
            loggedAx = true;
            fprintf(stderr, "[PAD] axes LX=%.2f LY=%.2f RX=%.2f RY=%.2f LT=%.2f RT=%.2f\n",
                    (double)g_axLX, (double)g_axLY, (double)g_axRX, (double)g_axRY,
                    (double)g_axLT, (double)g_axRT);
        }
    }
    memcpy(g_btnPrev, g_btn, sizeof(g_btn));
}

static void pad_fill_keyboard_state(BYTE* st)
{
    if (!g_pad && !g_joy) return;
    /* Also drive cursor/edge processing from here: the launcher
     * menu polls GetKeyboardState every frame but may not pump
     * the message queue as often. */
    poll_gamepad();
    auto setv = [&](int vk) { if (vk >= 0 && vk < 256) st[vk] |= 0x80; };
    if (g_relMouse) {
        float lx = pad_dead(g_axLX), ly = pad_dead(g_axLY);
        if (ly < -0.2f) setv('W');
        if (ly > 0.2f) setv('S');
        if (lx < -0.2f) setv('A');
        if (lx > 0.2f) setv('D');
        if (fabsf(g_axLX) > 0.92f || fabsf(g_axLY) > 0.92f) setv(VK_SHIFT);
        if (g_btn[SDL_CONTROLLER_BUTTON_A]) setv(VK_SPACE);
        if (g_btn[SDL_CONTROLLER_BUTTON_B]) setv(VK_CONTROL);
        if (g_btn[SDL_CONTROLLER_BUTTON_X]) setv(VK_LMENU);
        if (g_btn[SDL_CONTROLLER_BUTTON_Y]) setv('B');
        if (g_axRT > 0.35f) setv(VK_LBUTTON);
        if (g_axLT > 0.35f) setv(VK_RBUTTON);
        if (g_btn[SDL_CONTROLLER_BUTTON_START]) setv(VK_ESCAPE);
        if (g_btn[SDL_CONTROLLER_BUTTON_BACK]) setv(VK_TAB);
    } else {
        // Confirm = south button; in raw-joystick fallback some
        // pads report south/east swapped, so east also confirms
        // there (right-click stays on LT in that mode).
        bool confirm = g_btn[SDL_CONTROLLER_BUTTON_A] || g_axRT > 0.35f ||
                       (!g_pad && g_joy && g_btn[SDL_CONTROLLER_BUTTON_B]);
        if (confirm) setv(VK_LBUTTON);
        if (g_btn[SDL_CONTROLLER_BUTTON_B] || g_axLT > 0.35f) setv(VK_RBUTTON);
        if (g_btn[SDL_CONTROLLER_BUTTON_START] || g_btn[SDL_CONTROLLER_BUTTON_Y]) setv(VK_RETURN);
        if (g_btn[SDL_CONTROLLER_BUTTON_BACK]) setv(VK_TAB);
        /* Directional navigation: the menu code jumps its cursor
         * between regions on arrow edges (see MenuNavMove). */
        if (!g_kbActive) {
            if (g_btn[SDL_CONTROLLER_BUTTON_DPAD_UP] || g_axLY < -0.55f) setv(VK_UP);
            if (g_btn[SDL_CONTROLLER_BUTTON_DPAD_DOWN] || g_axLY > 0.55f) setv(VK_DOWN);
            if (g_btn[SDL_CONTROLLER_BUTTON_DPAD_LEFT] || g_axLX < -0.55f) setv(VK_LEFT);
            if (g_btn[SDL_CONTROLLER_BUTTON_DPAD_RIGHT] || g_axLX > 0.55f) setv(VK_RIGHT);
        }
    }
}

static void pump_sdl_events()
{
    poll_gamepad();
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        switch (ev.type) {
        case SDL_QUIT:
            push_msg(WM_QUIT, 0, 0);
            break;
        case SDL_CONTROLLERDEVICEADDED:
            if (!g_pad) {
                g_pad = SDL_GameControllerOpen(ev.cdevice.which);
                if (g_pad && getenv("CARN_DEBUG_INPUT"))
                    fprintf(stderr, "[PAD] controller added: %s\n", SDL_GameControllerName(g_pad));
            }
            break;
        case SDL_CONTROLLERDEVICEREMOVED:
            if (g_pad && ev.cdevice.which == SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(g_pad))) {
                SDL_GameControllerClose(g_pad);
                g_pad = nullptr;
                memset(g_btn, 0, sizeof(g_btn));
                memset(g_btnPrev, 0, sizeof(g_btnPrev));
                g_axLX = g_axLY = g_axRX = g_axRY = g_axLT = g_axRT = 0;
            }
            break;
        case SDL_JOYDEVICEADDED:
            if (!g_pad && !g_joy) pad_open_first();
            break;
        case SDL_JOYDEVICEREMOVED:
            if (g_joy && !g_pad && ev.jdevice.which == SDL_JoystickInstanceID(g_joy)) {
                SDL_JoystickClose(g_joy);
                g_joy = nullptr;
                memset(g_btn, 0, sizeof(g_btn));
                memset(g_btnPrev, 0, sizeof(g_btnPrev));
                g_axLX = g_axLY = g_axRX = g_axRY = g_axLT = g_axRT = 0;
            }
            break;
        case SDL_KEYDOWN: {
            UINT vk = vk_from_scancode(ev.key.keysym.scancode);
            if (!vk) vk = vk_from_keysym(ev.key.keysym.sym);
            if (vk) {
                LPARAM lp = MAKELPARAM(1, (WORD)ev.key.keysym.scancode);
                if (ev.key.repeat) lp |= (LPARAM)1 << 30;
                push_msg(WM_KEYDOWN, vk, lp);
            }
            break;
        }
        case SDL_KEYUP: {
            UINT vk = vk_from_scancode(ev.key.keysym.scancode);
            if (!vk) vk = vk_from_keysym(ev.key.keysym.sym);
            if (vk) push_msg(WM_KEYUP, vk, MAKELPARAM(1, (WORD)ev.key.keysym.scancode));
            break;
        }
        case SDL_MOUSEMOTION: {
            /* Drive WM_MOUSEMOVE from relative deltas accumulated
             * into the virtual cursor (see g_virtX). The motion
             * generated by our own SetCursorPos warps is dropped
             * (pending-warp flag): estimating the jump to subtract
             * it proved unreliable under XWayland. */
            int adjx = ev.motion.xrel, adjy = ev.motion.yrel;
            if (g_relMouse) {
                if (g_relSkip > 0) { g_relSkip--; break; }
                /* Pure relative deltas: accumulate into the virtual
                 * cursor and emit. No warp echoes exist in this
                 * mode; absolute x/y stay pinned at the center. */
                float sx = (g_logW && g_vpW > 0) ? (float)g_logW / (float)g_vpW : 1.0f;
                float sy = (g_logH && g_vpH > 0) ? (float)g_logH / (float)g_vpH : 1.0f;
                if (!g_virtInit) {
                    int vx = ev.motion.x, vy = ev.motion.y;
                    phys_to_logical(vx, vy);
                    g_virtX = vx; g_virtY = vy;
                    g_virtInit = true;
                } else {
                    int maxX = g_logW ? g_logW - 1 : 8192;
                    int maxY = g_logH ? g_logH - 1 : 8192;
                    g_virtX += (int)(adjx * sx);
                    g_virtY += (int)(adjy * sy);
                    if (g_virtX < 0) g_virtX = 0;
                    if (g_virtY < 0) g_virtY = 0;
                    if (g_virtX > maxX) g_virtX = maxX;
                    if (g_virtY > maxY) g_virtY = maxY;
                }
                push_msg(WM_MOUSEMOVE, ev.motion.state,
                         make_mouse_lparam(g_virtX, g_virtY), g_virtX, g_virtY);
                break;
            }
            if (g_warpX >= 0) {
                /* First motion event after our own warp = the warp
                 * echo (possibly coalesced with a sub-frame of hand
                 * movement): always discard it. Hand movement after
                 * the echo accumulates from the warp target, which
                 * is exactly where the virtual cursor already sits. */
                g_warpX = g_warpY = -1;
                break;
            }
            if (!g_virtInit) {
                int vx = ev.motion.x, vy = ev.motion.y;
                phys_to_logical(vx, vy);
                g_virtX = vx; g_virtY = vy;
                g_virtInit = true;
                /* Seed only: emitting this first position would be
                 * consumed as a delta from the engine's center seed
                 * (huge one-frame slam). */
                break;
            } else {
                float sx = (g_logW && g_vpW > 0) ? (float)g_logW / (float)g_vpW : 1.0f;
                float sy = (g_logH && g_vpH > 0) ? (float)g_logH / (float)g_vpH : 1.0f;
                int absx = ev.motion.x, absy = ev.motion.y;
                phys_to_logical(absx, absy);
                int expx = g_virtX + (int)(adjx * sx);
                int expy = g_virtY + (int)(adjy * sy);
                /* Reconcile with the absolute position: the first
                 * SDL motion after focus/window-show can carry an
                 * xrel computed from SDL's (0,0) origin, and external
                 * warps desync the accumulator. Real hand motion
                 * always agrees with the absolute position; a
                 * disagreement is a discontinuity - resync silently
                 * instead of emitting a garbage delta (camera slam). */
                if (abs(expx - absx) > 2 || abs(expy - absy) > 2) {
                    g_virtX = absx; g_virtY = absy;
                    break;
                }
                int maxX = g_logW ? g_logW - 1 : 8192;
                int maxY = g_logH ? g_logH - 1 : 8192;
                if (expx < 0) expx = 0;
                if (expy < 0) expy = 0;
                if (expx > maxX) expx = maxX;
                if (expy > maxY) expy = maxY;
                g_virtX = expx; g_virtY = expy;
            }
            push_msg(WM_MOUSEMOVE, ev.motion.state,
                     make_mouse_lparam(g_virtX, g_virtY), g_virtX, g_virtY);
            break;
        }
        case SDL_MOUSEBUTTONDOWN:
        case SDL_MOUSEBUTTONUP: {
            bool down = ev.type == SDL_MOUSEBUTTONDOWN;
            UINT msg = 0;
            WPARAM wp = 0;
            if (ev.button.button == SDL_BUTTON_LEFT) { msg = down ? WM_LBUTTONDOWN : WM_LBUTTONUP; wp = MK_LBUTTON; }
            else if (ev.button.button == SDL_BUTTON_RIGHT) { msg = down ? WM_RBUTTONDOWN : WM_RBUTTONUP; wp = MK_RBUTTON; }
            else if (ev.button.button == SDL_BUTTON_MIDDLE) { msg = down ? WM_MBUTTONDOWN : WM_MBUTTONUP; wp = MK_MBUTTON; }
            if (msg) {
                int bx = ev.button.x, by = ev.button.y;
                phys_to_logical(bx, by);
                push_msg(msg, wp, make_mouse_lparam(bx, by), bx, by);
            }
            break;
        }
        case SDL_MOUSEWHEEL:
            push_msg(WM_MOUSEWHEEL, (WPARAM)(ev.wheel.y << 16), make_mouse_lparam(0, 0));
            break;
        case SDL_WINDOWEVENT:
            if (ev.window.event == SDL_WINDOWEVENT_FOCUS_GAINED)
                push_msg(WM_ACTIVATE, WA_ACTIVE, 0);
            else if (ev.window.event == SDL_WINDOWEVENT_FOCUS_LOST)
                push_msg(WM_ACTIVATE, WA_INACTIVE, 0);
            else if (ev.window.event == SDL_WINDOWEVENT_CLOSE)
                push_msg(WM_CLOSE, 0, 0);
            else if (ev.window.event == SDL_WINDOWEVENT_EXPOSED)
                g_paintDirty = true;
            else if (ev.window.event == SDL_WINDOWEVENT_RESIZED)
                push_msg(WM_SIZE, SIZE_RESTORED, MAKELPARAM((WORD)ev.window.data1, (WORD)ev.window.data2));
            break;
        default:
            break;
        }
    }
    Uint64 now = SDL_GetTicks();
    for (auto& kv : g_timers) {
        if (now >= kv.second) {
            push_msg(WM_TIMER, kv.first, 0);
            kv.second = now + 16;
        }
    }
    if (g_queue.empty() && g_paintDirty) {
        g_paintDirty = false;
        push_msg(WM_PAINT, 0, 0);
    }
}

BOOL PeekMessageA(LPMSG lpMsg, HWND, UINT wMsgFilterMin, UINT wMsgFilterMax, UINT wRemoveMsg)
{
    if (g_queue.empty()) pump_sdl_events();
    if (g_queue.empty()) return FALSE;
    MSG m = g_queue.front();
    if ((wMsgFilterMin || wMsgFilterMax) && (m.message < wMsgFilterMin || m.message > wMsgFilterMax))
        return FALSE;
    if (wRemoveMsg & PM_REMOVE) g_queue.pop_front();
    if (lpMsg) *lpMsg = m;
    return TRUE;
}

BOOL GetMessageA(LPMSG lpMsg, HWND, UINT, UINT)
{
    for (;;) {
        if (PeekMessageA(lpMsg, nullptr, 0, 0, PM_REMOVE)) {
            if (lpMsg->message == WM_QUIT) return FALSE;
            return TRUE;
        }
        SDL_WaitEventTimeout(nullptr, 50);
    }
}

BOOL TranslateMessage(const MSG* lpMsg)
{
    if (!lpMsg || lpMsg->message != WM_KEYDOWN) return FALSE;
    BYTE st[256];
    GetKeyboardState(st);
    wchar_t buf[4] = { 0, 0, 0, 0 };
    int _tu = ToUnicodeEx((UINT)lpMsg->wParam, 0, st, buf, 4, 0, nullptr);
    if (_tu == 1 && buf[0]) {
        MSG m = *lpMsg;
        m.message = WM_CHAR;
        m.wParam = (WPARAM)buf[0];
        g_queue.push_front(m);
        return TRUE;
    }
    return FALSE;
}

LRESULT DispatchMessageA(const MSG* lpMsg)
{
    if (!lpMsg) return 0;
    if (g_wndproc) return g_wndproc(lpMsg->hwnd, lpMsg->message, lpMsg->wParam, lpMsg->lParam);
    return DefWindowProcA(lpMsg->hwnd, lpMsg->message, lpMsg->wParam, lpMsg->lParam);
}

LRESULT DefWindowProcA(HWND, UINT Msg, WPARAM, LPARAM)
{
    if (Msg == WM_CLOSE) PostQuitMessage(0);
    return 0;
}

BOOL PostQuitMessage(int)
{
    push_msg(WM_QUIT, 0, 0);
    return TRUE;
}

BOOL PostMessageA(HWND, UINT Msg, WPARAM wParam, LPARAM lParam)
{
    push_msg(Msg, wParam, lParam);
    return TRUE;
}

LRESULT SendMessageA(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam)
{
    if (g_wndproc) return g_wndproc(hWnd, Msg, wParam, lParam);
    return DefWindowProcA(hWnd, Msg, wParam, lParam);
}

UINT_PTR SetTimer(HWND, UINT_PTR nIDEvent, UINT uElapse, void*)
{
    Uint64 now = SDL_GetTicks();
    g_timers[nIDEvent] = now + (uElapse ? uElapse : 1);
    return nIDEvent;
}

BOOL KillTimer(HWND, UINT_PTR uIDEvent)
{
    g_timers.erase(uIDEvent);
    return TRUE;
}

BOOL InvalidateRect(HWND, const RECT*, BOOL)
{
    g_paintDirty = true;
    return TRUE;
}

BOOL RedrawWindow(HWND, const RECT*, HRGN, UINT)
{
    g_paintDirty = true;
    return TRUE;
}

/* ================= GDI ================= */

struct GdiObj {
    int kind = 0; /* 1 font, 2 bitmap, 3 brush, 4 pen */
    int height = 0;
    void* bits = nullptr;
    int w = 0, h = 0, bpp = 0, pitch = 0;
    bool owned = false;
    bool stock = false;
    COLORREF color = 0;
};

struct HDC__ {
    SDL_Window* window = nullptr;
    void* bits = nullptr;
    int w = 0, h = 0, bpp = 0, pitch = 0;
    GdiObj* font = nullptr;
    GdiObj* bitmap = nullptr;
    GdiObj* brush = nullptr;
    GdiObj* pen = nullptr;
    int curX = 0, curY = 0;
    COLORREF textColor = 0x000000;
    COLORREF bkColor = 0xFFFFFF;
    int bkMode = OPAQUE;
};

static HDC g_windowHdc = nullptr;

static void refresh_window_surface(HDC hdc)
{
    if (!hdc || !hdc->window) return;
    SDL_Surface* surf = SDL_GetWindowSurface(hdc->window);
    if (!surf) return;
    hdc->bits = surf->pixels;
    hdc->w = surf->w;
    hdc->h = surf->h;
    hdc->bpp = surf->format->BitsPerPixel;
    hdc->pitch = surf->pitch;
}

static void hdc_bind(HDC hdc)
{
    if (hdc->bitmap && hdc->bitmap->bits) {
        hdc->bits = hdc->bitmap->bits;
        hdc->w = hdc->bitmap->w;
        hdc->h = hdc->bitmap->h;
        hdc->bpp = hdc->bitmap->bpp;
        hdc->pitch = hdc->bitmap->pitch;
    } else if (hdc->window) {
        refresh_window_surface(hdc);
    }
}

HDC GetDC(HWND hWnd)
{
    if (!hWnd) hWnd = g_mainWindow;
    if (hWnd == g_mainWindow) {
        if (!g_windowHdc) {
            g_windowHdc = new HDC__();
            g_windowHdc->window = hWnd;
        }
        refresh_window_surface(g_windowHdc);
        return g_windowHdc;
    }
    HDC hdc = new HDC__();
    hdc->window = hWnd;
    refresh_window_surface(hdc);
    return hdc;
}

HDC GetDCEx(HWND hWnd, void*, DWORD) { return GetDC(hWnd); }

int ReleaseDC(HWND, HDC hDC)
{
    if (hDC && hDC->window) SDL_UpdateWindowSurface(hDC->window);
    return 1;
}

HDC CreateCompatibleDC(HDC)
{
    return new HDC__();
}

BOOL DeleteDC(HDC hDC)
{
    if (hDC && hDC != g_windowHdc) delete hDC;
    return TRUE;
}

HGDIOBJ SelectObject(HDC hDC, HGDIOBJ hObj)
{
    if (!hDC || !hObj) return nullptr;
    GdiObj* o = (GdiObj*)hObj;
    HGDIOBJ prev = nullptr;
    if (o->kind == 1) { prev = (HGDIOBJ)hDC->font; hDC->font = o; }
    else if (o->kind == 2) { prev = (HGDIOBJ)hDC->bitmap; hDC->bitmap = o; }
    else if (o->kind == 3) { prev = (HGDIOBJ)hDC->brush; hDC->brush = o; }
    else if (o->kind == 4) { prev = (HGDIOBJ)hDC->pen; hDC->pen = o; }
    hdc_bind(hDC);
    return prev;
}

BOOL DeleteObject(HGDIOBJ ho)
{
    GdiObj* o = (GdiObj*)ho;
    if (!o || o->stock) return TRUE;
    if (o->kind == 2 && o->owned) free(o->bits);
    delete o;
    return TRUE;
}

HFONT CreateFontA(int cHeight, int, int, int, int, DWORD, DWORD, DWORD, DWORD,
                  DWORD, DWORD, DWORD, DWORD, LPCSTR)
{
    GdiObj* o = new GdiObj();
    o->kind = 1;
    o->height = cHeight < 0 ? -cHeight : (cHeight ? cHeight : 16);
    o->owned = true;
    return (HFONT)o;
}

HGDIOBJ GetStockObject(int fnObject)
{
    static GdiObj blackBrush{ 3, 0, nullptr, 0, 0, 0, 0, false, true, 0x000000 };
    static GdiObj whiteBrush{ 3, 0, nullptr, 0, 0, 0, 0, false, true, 0xFFFFFF };
    static GdiObj nullBrush{ 3, 0, nullptr, 0, 0, 0, 0, false, true, 0xFFFFFFFF };
    static GdiObj blackPen{ 4, 0, nullptr, 0, 0, 0, 0, false, true, 0x000000 };
    static GdiObj whitePen{ 4, 0, nullptr, 0, 0, 0, 0, false, true, 0xFFFFFF };
    if (fnObject == WHITE_BRUSH) return (HGDIOBJ)&whiteBrush;
    if (fnObject == NULL_BRUSH) return (HGDIOBJ)&nullBrush;
    if (fnObject == BLACK_PEN) return (HGDIOBJ)&blackPen;
    if (fnObject == WHITE_PEN) return (HGDIOBJ)&whitePen;
    return (HGDIOBJ)&blackBrush;
}

HPEN CreatePen(int, int, COLORREF crColor)
{
    GdiObj* o = new GdiObj();
    o->kind = 4;
    o->color = crColor;
    o->owned = true;
    return (HPEN)o;
}

HBRUSH CreateSolidBrush(COLORREF color)
{
    GdiObj* o = new GdiObj();
    o->kind = 3;
    o->color = color;
    o->owned = true;
    return (HBRUSH)o;
}

COLORREF SetTextColor(HDC hDC, COLORREF color)
{
    if (!hDC) return 0;
    COLORREF prev = hDC->textColor;
    hDC->textColor = color;
    return prev;
}

COLORREF SetBkColor(HDC hDC, COLORREF color)
{
    if (!hDC) return 0;
    COLORREF prev = hDC->bkColor;
    hDC->bkColor = color;
    return prev;
}

int SetBkMode(HDC hDC, int mode)
{
    if (!hDC) return 0;
    int prev = hDC->bkMode;
    hDC->bkMode = mode;
    return prev;
}

/* ---- embedded TTF rasterization (stb_truetype) ---- */

static stbtt_fontinfo g_ttf;
static unsigned char* g_ttfData = nullptr;
static bool g_ttfTried = false;
static bool g_ttfOk = false;

static bool load_ttf_font()
{
    if (g_ttfTried) return g_ttfOk;
    g_ttfTried = true;
    static const char* candidates[] = {
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        "/usr/share/fonts/truetype/ubuntu/Ubuntu-R.ttf",
        "/usr/share/fonts/dejavu/DejaVuSans.ttf",
        nullptr
    };
    for (int i = 0; candidates[i]; i++) {
        FILE* f = ::fopen(candidates[i], "rb");
        if (!f) continue;
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        g_ttfData = (unsigned char*)malloc(sz);
        if (g_ttfData && fread(g_ttfData, 1, sz, f) == (size_t)sz) {
            if (stbtt_InitFont(&g_ttf, g_ttfData, 0)) { g_ttfOk = true; fclose(f); return true; }
        }
        free(g_ttfData); g_ttfData = nullptr;
        fclose(f);
    }
    return false;
}

struct GlyphBmp {
    int w = 0, h = 0, xoff = 0, yoff = 0, advance = 0;
    std::vector<uint8_t> alpha;
};

static std::map<int, GlyphBmp> g_glyphCache;

static const GlyphBmp* get_glyph(int code, int pixelHeight)
{
    if (!load_ttf_font()) return nullptr;
    if (pixelHeight <= 0) pixelHeight = 16;
    int key = (pixelHeight << 16) | (code & 0xFFFF);
    auto it = g_glyphCache.find(key);
    if (it != g_glyphCache.end()) return &it->second;
    GlyphBmp g;
    float scale = stbtt_ScaleForPixelHeight(&g_ttf, (float)pixelHeight);
    int gi = stbtt_FindGlyphIndex(&g_ttf, code);
    int adv = 0, lsb = 0;
    stbtt_GetGlyphHMetrics(&g_ttf, gi, &adv, &lsb);
    g.advance = (int)(adv * scale + 0.5f);
    unsigned char* bm = stbtt_GetGlyphBitmap(&g_ttf, 0, scale, gi, &g.w, &g.h, &g.xoff, &g.yoff);
    if (bm) {
        g.alpha.assign(bm, bm + (size_t)g.w * g.h);
        stbtt_FreeBitmap(bm, nullptr);
    }
    auto inserted = g_glyphCache.insert(std::make_pair(key, std::move(g)));
    return &inserted.first->second;
}

static int font_height_of(HDC hdc)
{
    return (hdc && hdc->font) ? hdc->font->height : 16;
}

static int font_ascent(int pixelHeight)
{
    if (!load_ttf_font()) return pixelHeight;
    int asc = 0, desc = 0, lineGap = 0;
    float scale = stbtt_ScaleForPixelHeight(&g_ttf, (float)pixelHeight);
    stbtt_GetFontVMetrics(&g_ttf, &asc, &desc, &lineGap);
    (void)desc; (void)lineGap;
    return (int)(asc * scale + 0.5f);
}

static void blend_pixel(void* bits, int pitch, int bpp, int x, int y,
                        int r, int g, int b, int a)
{
    if (a <= 0) return;
    if (bpp == 16) {
        WORD* row = (WORD*)((char*)bits + y * pitch + x * 2);
        WORD v = *row;
        int dr = ((v >> 10) & 31) * 255 / 31;
        int dg = ((v >> 5) & 31) * 255 / 31;
        int db = (v & 31) * 255 / 31;
        int nr = (r * a + dr * (255 - a)) / 255;
        int ng = (g * a + dg * (255 - a)) / 255;
        int nb = (b * a + db * (255 - a)) / 255;
        *row = (WORD)(((nr >> 3) << 10) | ((ng >> 3) << 5) | (nb >> 3));
    } else if (bpp == 32) {
        uint32_t* row = (uint32_t*)((char*)bits + y * pitch + x * 4);
        uint32_t v = *row;
        int dr = (int)((v >> 16) & 0xFF);
        int dg = (int)((v >> 8) & 0xFF);
        int db = (int)(v & 0xFF);
        int nr = (r * a + dr * (255 - a)) / 255;
        int ng = (g * a + dg * (255 - a)) / 255;
        int nb = (b * a + db * (255 - a)) / 255;
        *row = 0xFF000000u | ((uint32_t)nr << 16) | ((uint32_t)ng << 8) | (uint32_t)nb;
    }
}

static void fill_pixel_solid(void* bits, int pitch, int bpp, int x, int y, int r, int g, int b)
{
    if (bpp == 16) {
        WORD* row = (WORD*)((char*)bits + y * pitch + x * 2);
        *row = (WORD)(((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));
    } else if (bpp == 32) {
        uint32_t* row = (uint32_t*)((char*)bits + y * pitch + x * 4);
        *row = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    }
}

BOOL TextOutA(HDC hDC, int nXStart, int nYStart, LPCSTR lpString, int cchString)
{
    if (!hDC || !lpString) return FALSE;
    hdc_bind(hDC);
    if (!hDC->bits) return FALSE;
    int ph = font_height_of(hDC);
    int ascent = font_ascent(ph);
    int fr = (int)(hDC->textColor & 0xFF), fg = (int)((hDC->textColor >> 8) & 0xFF), fb = (int)((hDC->textColor >> 16) & 0xFF);
    int br = (int)(hDC->bkColor & 0xFF), bg = (int)((hDC->bkColor >> 8) & 0xFF), bb = (int)((hDC->bkColor >> 16) & 0xFF);
    int x = nXStart;
    for (int i = 0; i < cchString && lpString[i]; i++) {
        unsigned char ch = (unsigned char)lpString[i];
        const GlyphBmp* g = get_glyph(ch, ph);
        if (!g) { x += ph / 2; continue; }
        int gy = nYStart + ascent + g->yoff;
        if (hDC->bkMode == OPAQUE) {
            for (int yy = 0; yy < g->h; yy++) {
                int py = gy + yy;
                if (py < 0 || py >= hDC->h) continue;
                for (int xx = 0; xx < g->w; xx++) {
                    int px = x + g->xoff + xx;
                    if (px < 0 || px >= hDC->w) continue;
                    fill_pixel_solid(hDC->bits, hDC->pitch, hDC->bpp, px, py, br, bg, bb);
                }
            }
        }
        for (int yy = 0; yy < g->h; yy++) {
            int py = gy + yy;
            if (py < 0 || py >= hDC->h) continue;
            for (int xx = 0; xx < g->w; xx++) {
                int px = x + g->xoff + xx;
                if (px < 0 || px >= hDC->w) continue;
                int a = g->alpha[(size_t)yy * g->w + xx];
                if (a) blend_pixel(hDC->bits, hDC->pitch, hDC->bpp, px, py, fr, fg, fb, a);
            }
        }
        x += g->advance;
    }
    if (hDC->window) SDL_UpdateWindowSurface(hDC->window);
    return TRUE;
}

BOOL GetTextExtentPointA(HDC hDC, LPCSTR lpString, int cchString, SIZE* lpSize)
{
    if (!lpSize) return FALSE;
    int ph = font_height_of(hDC);
    int total = 0;
    for (int i = 0; i < cchString && lpString && lpString[i]; i++) {
        const GlyphBmp* g = get_glyph((unsigned char)lpString[i], ph);
        total += g ? g->advance : ph / 2;
    }
    lpSize->cx = total;
    lpSize->cy = ph;
    return TRUE;
}

int DrawTextA(HDC hDC, LPCSTR lpchText, int cchText, RECT* lprc, UINT format)
{
    if (!hDC || !lpchText || !lprc) return 0;
    int ph = font_height_of(hDC);
    int lineH = ph + 2;
    int maxW = lprc->right - lprc->left;
    int y = lprc->top;
    int drawn = 0;
    /* Simple layout: split on '\n'; wrap words when DT_WORDBREAK. */
    std::string text(lpchText, cchText > 0 ? (size_t)cchText : strlen(lpchText));
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t nl = text.find('\n', pos);
        std::string line = text.substr(pos, (nl == std::string::npos ? text.size() : nl) - pos);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        /* word wrap */
        std::vector<std::string> rows;
        if (format & DT_WORDBREAK) {
            std::string cur;
            size_t i = 0;
            while (i <= line.size()) {
                size_t sp = line.find(' ', i);
                std::string word = line.substr(i, (sp == std::string::npos ? line.size() : sp) - i);
                std::string trial = cur.empty() ? word : cur + " " + word;
                SIZE sz{ 0, 0 };
                GetTextExtentPointA(hDC, trial.c_str(), (int)trial.size(), &sz);
                if (sz.cx > maxW && !cur.empty()) { rows.push_back(cur); cur = word; }
                else cur = trial;
                if (sp == std::string::npos) break;
                i = sp + 1;
            }
            rows.push_back(cur);
        } else {
            rows.push_back(line);
        }
        for (const std::string& row : rows) {
            SIZE sz{ 0, 0 };
            GetTextExtentPointA(hDC, row.c_str(), (int)row.size(), &sz);
            int x = lprc->left;
            if (format & DT_CENTER) x = lprc->left + (maxW - sz.cx) / 2;
            else if (format & DT_RIGHT) x = lprc->right - sz.cx;
            TextOutA(hDC, x, y, row.c_str(), (int)row.size());
            y += lineH;
            drawn++;
            if (!(format & DT_WORDBREAK) && !(format & DT_SINGLELINE)) break;
        }
        if (nl == std::string::npos) break;
        pos = nl + 1;
        if (format & DT_SINGLELINE) break;
    }
    if (format & DT_CALCRECT) lprc->bottom = y;
    return drawn;
}

HBITMAP CreateDIBSection(HDC, const BITMAPINFO* pbmi, UINT, void** ppvBits, HANDLE, DWORD)
{
    if (!pbmi || !ppvBits) return nullptr;
    int w = pbmi->bmiHeader.biWidth;
    int h = pbmi->bmiHeader.biHeight; if (h < 0) h = -h;
    int bpp = pbmi->bmiHeader.biBitCount;
    if (w <= 0 || h <= 0 || (bpp != 16 && bpp != 24 && bpp != 32)) return nullptr;
    int pitch = w * (bpp / 8);
    void* bits = calloc((size_t)pitch * h, 1);
    if (!bits) return nullptr;
    *ppvBits = bits;
    GdiObj* o = new GdiObj();
    o->kind = 2; o->bits = bits; o->w = w; o->h = h; o->bpp = bpp; o->pitch = pitch; o->owned = true;
    return (HBITMAP)o;
}

HBITMAP CreateCompatibleBitmap(HDC, int nWidth, int nHeight)
{
    if (nWidth <= 0 || nHeight <= 0) return nullptr;
    GdiObj* o = new GdiObj();
    o->kind = 2; o->w = nWidth; o->h = nHeight; o->bpp = 32; o->pitch = nWidth * 4;
    o->bits = calloc((size_t)o->pitch * nHeight, 1);
    o->owned = true;
    return (HBITMAP)o;
}

static void read_pixel_rgb(HDC hdc, int x, int y, int& r, int& g, int& b)
{
    r = g = b = 0;
    if (!hdc->bits) return;
    if (hdc->bpp == 16) {
        WORD v = *(const WORD*)((const char*)hdc->bits + y * hdc->pitch + x * 2);
        r = ((v >> 10) & 31) * 255 / 31;
        g = ((v >> 5) & 31) * 255 / 31;
        b = (v & 31) * 255 / 31;
    } else if (hdc->bpp == 32) {
        uint32_t v = *(const uint32_t*)((const char*)hdc->bits + y * hdc->pitch + x * 4);
        r = (int)((v >> 16) & 0xFF); g = (int)((v >> 8) & 0xFF); b = (int)(v & 0xFF);
    } else if (hdc->bpp == 24) {
        const unsigned char* p = (const unsigned char*)hdc->bits + y * hdc->pitch + x * 3;
        b = p[0]; g = p[1]; r = p[2];
    }
}

static void write_pixel_rgb(HDC hdc, int x, int y, int r, int g, int b)
{
    if (!hdc->bits) return;
    if (hdc->bpp == 16) {
        WORD* row = (WORD*)((char*)hdc->bits + y * hdc->pitch + x * 2);
        *row = (WORD)(((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));
    } else if (hdc->bpp == 32) {
        uint32_t* row = (uint32_t*)((char*)hdc->bits + y * hdc->pitch + x * 4);
        *row = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    } else if (hdc->bpp == 24) {
        unsigned char* p = (unsigned char*)hdc->bits + y * hdc->pitch + x * 3;
        p[0] = (unsigned char)b; p[1] = (unsigned char)g; p[2] = (unsigned char)r;
    }
}

/* On-screen keyboard overlay (gamepad text entry), drawn into
 * the window surface right before presentation. Layout mirrors
 * kb_activate(): 4 character rows + action row (SPACE/DEL/
 * ENTER/EXIT spans by column). */
static void draw_keyboard_overlay(HDC hdc, int fx, int fy, int fw, int fh)
{
    if (!g_kbActive || !hdc || !hdc->bits) return;
    int panelH = fh / 3;
    int panelY = fy + fh - panelH;
    int cellW = fw / 10;
    int cellH = panelH / 5;
    if (cellW < 8 || cellH < 8) return;
    for (int y = panelY; y < fy + fh && y < hdc->h; y++)
        for (int x = fx; x < fx + fw && x < hdc->w; x++)
            if (y >= 0 && x >= 0)
                fill_pixel_solid(hdc->bits, hdc->pitch, hdc->bpp, x, y, 24, 24, 28);
    HFONT oldFont = (HFONT)SelectObject(hdc, CreateFontA(18, 0, 0, 0, 0, 0, 0, 0, ANSI_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH, nullptr));
    SetBkMode(hdc, TRANSPARENT);
    static const char* actNames[4] = { "SPACE", "DEL", "ENTER", "EXIT" };
    static const int actCols[4] = { 0, 5, 7, 9 };
    static const int actSpans[4] = { 5, 2, 2, 1 };
    for (int r = 0; r < 5; r++) {
        int len = (r < 4) ? (int)strlen(g_kbRows[r]) : 4;
        for (int c = 0; c < len; c++) {
            int cellX, cellW2;
            char lab[8];
            const char* label;
            if (r < 4) {
                cellX = fx + c * cellW;
                cellW2 = cellW;
                lab[0] = g_kbRows[r][c]; lab[1] = 0;
                label = lab;
            } else {
                cellX = fx + actCols[c] * cellW;
                cellW2 = actSpans[c] * cellW;
                label = actNames[c];
            }
            bool sel = (r == g_kbRow && c == g_kbCol);
            int rr = sel ? 170 : 52, gg = sel ? 130 : 56, bb = sel ? 40 : 64;
            for (int y = panelY + r * cellH + 2; y < panelY + (r + 1) * cellH - 2 && y < hdc->h; y++)
                for (int x = cellX + 2; x < cellX + cellW2 - 2 && x < hdc->w; x++)
                    if (x >= 0 && y >= 0)
                        fill_pixel_solid(hdc->bits, hdc->pitch, hdc->bpp, x, y, rr, gg, bb);
            SetTextColor(hdc, sel ? 0x000000 : 0xE8E8E8);
            TextOutA(hdc, cellX + cellW2 / 2 - 6, panelY + r * cellH + cellH / 2 - 9, label, (int)strlen(label));
        }
    }
    if (oldFont) SelectObject(hdc, oldFont);
}

BOOL BitBlt(HDC hdcDest, int xDest, int yDest, int w, int h, HDC hdcSrc, int xSrc, int ySrc, DWORD)
{
    if (!hdcDest || !hdcSrc || w <= 0 || h <= 0) return FALSE;
    hdc_bind(hdcDest);
    hdc_bind(hdcSrc);
    if (!hdcDest->bits || !hdcSrc->bits) return FALSE;
    /* Full-frame blits into a smaller window surface (handheld
     * panels): scale-to-fit with black bars instead of clipping
     * the right/bottom of the 1024x768 logical frame. */
    if (hdcDest->window && xDest == 0 && yDest == 0 && xSrc == 0 && ySrc == 0 &&
        w >= hdcSrc->w && h >= hdcSrc->h &&
        (hdcDest->w != hdcSrc->w || hdcDest->h != hdcSrc->h)) {
        float sx = hdcDest->w / (float)hdcSrc->w;
        float sy = hdcDest->h / (float)hdcSrc->h;
        float s = sx < sy ? sx : sy;
        int dw = (int)(hdcSrc->w * s), dh = (int)(hdcSrc->h * s);
        int ox = (hdcDest->w - dw) / 2, oy = (hdcDest->h - dh) / 2;
        for (int y = 0; y < hdcDest->h; y++)
            for (int x = 0; x < hdcDest->w; x++)
                fill_pixel_solid(hdcDest->bits, hdcDest->pitch, hdcDest->bpp, x, y, 0, 0, 0);
        for (int yy = 0; yy < dh; yy++) {
            int sy2 = yy * hdcSrc->h / dh;
            for (int xx = 0; xx < dw; xx++) {
                int sx2 = xx * hdcSrc->w / dw;
                int r, g, b;
                read_pixel_rgb(hdcSrc, sx2, sy2, r, g, b);
                write_pixel_rgb(hdcDest, ox + xx, oy + yy, r, g, b);
            }
        }
        if (g_kbActive) draw_keyboard_overlay(hdcDest, ox, oy, dw, dh);
        SDL_UpdateWindowSurface(hdcDest->window);
        return TRUE;
    }
    for (int yy = 0; yy < h; yy++) {
        int dy = yDest + yy, sy = ySrc + yy;
        if (dy < 0 || dy >= hdcDest->h || sy < 0 || sy >= hdcSrc->h) continue;
        for (int xx = 0; xx < w; xx++) {
            int dx = xDest + xx, sx = xSrc + xx;
            if (dx < 0 || dx >= hdcDest->w || sx < 0 || sx >= hdcSrc->w) continue;
            int r, g, b;
            read_pixel_rgb(hdcSrc, sx, sy, r, g, b);
            write_pixel_rgb(hdcDest, dx, dy, r, g, b);
        }
    }
    if (g_kbActive && hdcDest->window)
        draw_keyboard_overlay(hdcDest, 0, 0, hdcDest->w, hdcDest->h);
    if (hdcDest->window) SDL_UpdateWindowSurface(hdcDest->window);
    return TRUE;
}

BOOL StretchBlt(HDC hdcDest, int xDest, int yDest, int wDest, int hDest,
                HDC hdcSrc, int xSrc, int ySrc, int wSrc, int hSrc, DWORD)
{
    if (!hdcDest || !hdcSrc || wDest <= 0 || hDest <= 0 || wSrc <= 0 || hSrc <= 0) return FALSE;
    hdc_bind(hdcDest);
    hdc_bind(hdcSrc);
    if (!hdcDest->bits || !hdcSrc->bits) return FALSE;
    for (int yy = 0; yy < hDest; yy++) {
        int dy = yDest + yy;
        if (dy < 0 || dy >= hdcDest->h) continue;
        int sy = ySrc + (yy * hSrc) / hDest;
        if (sy < 0 || sy >= hdcSrc->h) continue;
        for (int xx = 0; xx < wDest; xx++) {
            int dx = xDest + xx;
            if (dx < 0 || dx >= hdcDest->w) continue;
            int sx = xSrc + (xx * wSrc) / wDest;
            if (sx < 0 || sx >= hdcSrc->w) continue;
            int r, g, b;
            read_pixel_rgb(hdcSrc, sx, sy, r, g, b);
            write_pixel_rgb(hdcDest, dx, dy, r, g, b);
        }
    }
    if (hdcDest->window) SDL_UpdateWindowSurface(hdcDest->window);
    return TRUE;
}

BOOL FillRect(HDC hDC, const RECT* lprc, HBRUSH hbr)
{
    if (!hDC || !lprc) return FALSE;
    hdc_bind(hDC);
    if (!hDC->bits) return FALSE;
    COLORREF c = (hbr && ((GdiObj*)hbr)->kind == 3) ? ((GdiObj*)hbr)->color : 0;
    int r = (int)(c & 0xFF), g = (int)((c >> 8) & 0xFF), b = (int)((c >> 16) & 0xFF);
    for (int y = lprc->top; y < lprc->bottom; y++) {
        if (y < 0 || y >= hDC->h) continue;
        for (int x = lprc->left; x < lprc->right; x++) {
            if (x < 0 || x >= hDC->w) continue;
            write_pixel_rgb(hDC, x, y, r, g, b);
        }
    }
    if (hDC->window) SDL_UpdateWindowSurface(hDC->window);
    return TRUE;
}

BOOL Rectangle(HDC hDC, int left, int top, int right, int bottom)
{
    RECT rc{ left, top, right, bottom };
    return FrameRect(hDC, &rc, (HBRUSH)hDC->brush);
}

BOOL FrameRect(HDC hDC, const RECT* lprc, HBRUSH hbr)
{
    if (!hDC || !lprc) return FALSE;
    hdc_bind(hDC);
    if (!hDC->bits) return FALSE;
    COLORREF c = (hbr && ((GdiObj*)hbr)->kind == 3) ? ((GdiObj*)hbr)->color : 0;
    int r = (int)(c & 0xFF), g = (int)((c >> 8) & 0xFF), b = (int)((c >> 16) & 0xFF);
    auto plot = [&](int x, int y) {
        if (x >= 0 && x < hDC->w && y >= 0 && y < hDC->h) write_pixel_rgb(hDC, x, y, r, g, b);
    };
    for (int x = lprc->left; x < lprc->right; x++) { plot(x, lprc->top); plot(x, lprc->bottom - 1); }
    for (int y = lprc->top; y < lprc->bottom; y++) { plot(lprc->left, y); plot(lprc->right - 1, y); }
    if (hDC->window) SDL_UpdateWindowSurface(hDC->window);
    return TRUE;
}

BOOL MoveToEx(HDC hDC, int X, int Y, POINT* lpPoint)
{
    if (!hDC) return FALSE;
    if (lpPoint) { lpPoint->x = hDC->curX; lpPoint->y = hDC->curY; }
    hDC->curX = X;
    hDC->curY = Y;
    return TRUE;
}

BOOL LineTo(HDC hDC, int nXEnd, int nYEnd)
{
    if (!hDC) return FALSE;
    hdc_bind(hDC);
    if (!hDC->bits) return FALSE;
    COLORREF c = (hDC->pen && hDC->pen->kind == 4) ? hDC->pen->color : 0x000000;
    int r = (int)(c & 0xFF), g = (int)((c >> 8) & 0xFF), b = (int)((c >> 16) & 0xFF);
    int x0 = hDC->curX, y0 = hDC->curY;
    int dx = abs(nXEnd - x0), dy = abs(nYEnd - y0);
    int sx = x0 < nXEnd ? 1 : -1, sy = y0 < nYEnd ? 1 : -1;
    int err = dx - dy;
    for (;;) {
        write_pixel_rgb(hDC, x0, y0, r, g, b);
        if (x0 == nXEnd && y0 == nYEnd) break;
        int e2 = 2 * err;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 < dx) { err += dx; y0 += sy; }
    }
    hDC->curX = nXEnd;
    hDC->curY = nYEnd;
    if (hDC->window) SDL_UpdateWindowSurface(hDC->window);
    return TRUE;
}

BOOL PatBlt(HDC hDC, int nXLeft, int nYLeft, int nWidth, int nHeight, DWORD dwRop)
{
    if (!hDC) return FALSE;
    hdc_bind(hDC);
    if (!hDC->bits) return FALSE;
    COLORREF c = (hDC->brush && hDC->brush->kind == 3) ? hDC->brush->color : 0xFFFFFF;
    int r = (int)(c & 0xFF), g = (int)((c >> 8) & 0xFF), b = (int)((c >> 16) & 0xFF);
    for (int y = nYLeft; y < nYLeft + nHeight; y++) {
        if (y < 0 || y >= hDC->h) continue;
        for (int x = nXLeft; x < nXLeft + nWidth; x++) {
            if (x < 0 || x >= hDC->w) continue;
            if (dwRop == PATINVERT) {
                int rr, gg, bb;
                read_pixel_rgb(hDC, x, y, rr, gg, bb);
                write_pixel_rgb(hDC, x, y, 255 - rr, 255 - gg, 255 - bb);
            } else {
                write_pixel_rgb(hDC, x, y, r, g, b);
            }
        }
    }
    if (hDC->window) SDL_UpdateWindowSurface(hDC->window);
    return TRUE;
}

DWORD GetEnvironmentVariableA(LPCSTR lpName, LPSTR lpBuffer, DWORD nSize)
{
    if (!lpName) return 0;
    const char* v = getenv(lpName);
    if (!v) return 0;
    DWORD len = (DWORD)strlen(v);
    if (lpBuffer && nSize > 0) {
        DWORD copy = len < nSize ? len : nSize - 1;
        memcpy(lpBuffer, v, copy);
        lpBuffer[copy] = 0;
    }
    return len;
}

HINSTANCE ShellExecuteA(HWND, LPCSTR, LPCSTR lpFile, LPCSTR, LPCSTR, int)
{
    if (!lpFile) return (HINSTANCE)(intptr_t)2;
    pid_t pid = fork();
    if (pid == 0) {
        execlp("xdg-open", "xdg-open", lpFile, (char*)nullptr);
        _exit(127);
    }
    return (HINSTANCE)(intptr_t)33;
}

HDC BeginPaint(HWND hWnd, PAINTSTRUCT* lpPaint)
{
    HDC hdc = GetDC(hWnd);
    if (lpPaint) {
        memset(lpPaint, 0, sizeof(*lpPaint));
        lpPaint->hdc = hdc;
        GetClientRect(hWnd, &lpPaint->rcPaint);
    }
    g_paintDirty = false;
    return hdc;
}

BOOL EndPaint(HWND hWnd, const PAINTSTRUCT*)
{
    if (hWnd) SDL_UpdateWindowSurface(hWnd);
    return TRUE;
}

int GetObjectA(HGDIOBJ h, int cBuffer, LPVOID lpvObject)
{
    GdiObj* o = (GdiObj*)h;
    if (!o || !lpvObject || cBuffer < (int)sizeof(BITMAP)) return 0;
    BITMAP* bm = (BITMAP*)lpvObject;
    memset(bm, 0, sizeof(*bm));
    if (o->kind == 2) {
        bm->bmWidth = o->w;
        bm->bmHeight = o->h;
        bm->bmWidthBytes = o->pitch;
        bm->bmPlanes = 1;
        bm->bmBitsPixel = (WORD)o->bpp;
        bm->bmBits = o->bits;
    }
    return (int)sizeof(BITMAP);
}

HICON LoadIconA(HINSTANCE, LPCSTR) { return (HICON)(intptr_t)1; }

HBITMAP LoadImageA(HINSTANCE, LPCSTR, UINT, int cx, int cy, UINT)
{
    GdiObj* o = new GdiObj();
    o->kind = 2; o->w = cx > 0 ? cx : 1; o->h = cy > 0 ? cy : 1; o->bpp = 32; o->pitch = o->w * 4;
    o->bits = calloc((size_t)o->pitch * o->h, 1);
    o->owned = true;
    return (HBITMAP)o;
}

/* ================= WGL over SDL_GL ================= */

static SDL_Window* window_of_hdc(HDC hDC)
{
    if (hDC && hDC->window) return hDC->window;
    return g_mainWindow;
}

BOOL ChoosePixelFormat(HDC hDC, const PIXELFORMATDESCRIPTOR* ppfd)
{
    (void)hDC;
#ifdef CARN_GLES
    /* OpenGL ES 3.0 context (ARM handhelds with KMSDRM/SDL). */
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
#endif
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, ppfd ? ppfd->cDepthBits : 24);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
    return TRUE;
}

int SetPixelFormat(HDC, int, const PIXELFORMATDESCRIPTOR*) { return TRUE; }

HGLRC wglCreateContext(HDC hDC)
{
    SDL_Window* win = window_of_hdc(hDC);
    if (!win) return nullptr;
    return (HGLRC)SDL_GL_CreateContext(win);
}

HGLRC wglGetCurrentContext(void) { return (HGLRC)SDL_GL_GetCurrentContext(); }

BOOL wglMakeCurrent(HDC hDC, HGLRC hglrc)
{
    SDL_Window* win = window_of_hdc(hDC);
    if (!win) return FALSE;
    /* NULL context = unbind (used before context deletion). */
    return SDL_GL_MakeCurrent(win, (SDL_GLContext)hglrc) == 0 ? TRUE : FALSE;
}

BOOL wglDeleteContext(HGLRC hglrc)
{
    if (hglrc) SDL_GL_DeleteContext((SDL_GLContext)hglrc);
    return TRUE;
}

void* wglGetProcAddress(const char* lpszProc)
{
    return (void*)SDL_GL_GetProcAddress(lpszProc);
}

BOOL SwapBuffers(HDC hDC)
{
    SDL_Window* win = window_of_hdc(hDC);
    if (win) SDL_GL_SwapWindow(win);
    return TRUE;
}

/* DirectDraw stubs (only referenced by dead/legacy paths in _gl). */
HRESULT IDirectDraw::GetVerticalBlankStatus(BOOL* pb) { if (pb) *pb = TRUE; return DD_OK; }
HRESULT IDirectDraw::SetCooperativeLevel(HWND, DWORD) { return DD_OK; }
HRESULT IDirectDraw::SetDisplayMode(DWORD, DWORD, DWORD, DWORD, DWORD) { return DD_OK; }
HRESULT IDirectDraw::CreateSurface(void*, void**, void*) { return DD_OK; }
HRESULT IDirectDraw::RestoreAllSurfaces() { return DD_OK; }
HRESULT IDirectDraw2::GetVerticalBlankStatus(BOOL* pb) { if (pb) *pb = TRUE; return DD_OK; }
HRESULT IDirectDraw2::SetCooperativeLevel(HWND, DWORD) { return DD_OK; }
HRESULT IDirectDraw2::SetDisplayMode(DWORD, DWORD, DWORD, DWORD, DWORD) { return DD_OK; }

/* ================= entry point ================= */

int main(int argc, char** argv)
{
    __argc = argc;
    __argv = argv;
    /* Video driver selection: on handhelds the session may be a
     * Wayland compositor (JELOS), X11 (ArkOS) or bare KMSDRM.
     * Forcing kmsdrm fails window creation when a compositor
     * already holds DRM master ("Can't window GBM/EGL surfaces").
     * Probe candidates with a throwaway window and keep the first
     * driver that can actually create one (respecting an explicit
     * SDL_VIDEODRIVER from the environment/launcher). */
    {
        const char* envDrv = getenv("SDL_VIDEODRIVER");
        const char* tries[4];
        int nTries = 0;
        if (envDrv && *envDrv) {
            tries[nTries++] = nullptr; // placeholder replaced below
            tries[0] = envDrv;
        } else {
            // Target devices are KMSDRM-only; try it first, then
            // fall back to a compositor session if one exists.
            tries[nTries++] = "kmsdrm";
            tries[nTries++] = "wayland";
            tries[nTries++] = "x11";
            tries[nTries++] = nullptr;
        }
        bool videoOk = false;
        for (int i = 0; i < nTries; i++) {
            const char* drv = tries[i];
            if (drv) SDL_setenv("SDL_VIDEODRIVER", drv, 1);
            else unsetenv("SDL_VIDEODRIVER");
            if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
                fprintf(stderr, "[SHIM] video driver %s: init failed (%s)\n",
                        drv ? drv : "<padrao>", SDL_GetError());
                SDL_ClearError();
                continue;
            }
            SDL_Window* probe = SDL_CreateWindow("carn-probe", SDL_WINDOWPOS_UNDEFINED,
                                                 SDL_WINDOWPOS_UNDEFINED, 64, 64, SDL_WINDOW_HIDDEN);
            if (probe) {
                fprintf(stderr, "[SHIM] video driver ok: %s\n", drv ? drv : "<padrao>");
                SDL_DestroyWindow(probe);
                videoOk = true;
                break;
            }
            fprintf(stderr, "[SHIM] video driver %s: window creation failed (%s)\n",
                    drv ? drv : "<padrao>", SDL_GetError());
            SDL_ClearError();
            SDL_Quit();
        }
        if (!videoOk) {
            // Last resort: default init and let the app report errors.
            unsetenv("SDL_VIDEODRIVER");
            if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
                fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
                return 1;
            }
            fprintf(stderr, "[SHIM] nenhum driver de video sondado passou; usando padrao do SDL\n");
        }
    }
    pad_open_first();
    std::string cmd;
    for (int i = 1; i < argc; i++) {
        if (i > 1) cmd += ' ';
        cmd += argv[i];
    }
    int r = WinMain(nullptr, nullptr, (LPSTR)cmd.c_str(), SW_SHOW);
    SDL_Quit();
    return r;
}
