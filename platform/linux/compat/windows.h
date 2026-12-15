/*
 * Minimal Win32 compatibility layer for the Linux port.
 *
 * On Linux (_linux defined) the engine's #include <windows.h> resolves
 * to this header instead of the Windows SDK. It provides the subset of
 * the Win32/GDI/kernel API the Carnivores CE engine and launcher use,
 * implemented over SDL2 + POSIX in wincompat.cpp.
 *
 * Types keep Win32 sizes/semantics where they matter for file formats
 * (DWORD/LONG are 32-bit), while handles/pointers are native 64-bit.
 */
#ifndef _WINCOMPAT_WINDOWS_H
#define _WINCOMPAT_WINDOWS_H

#ifdef _linux

/* Standard + SDL headers first (before min/max macros below). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdint.h>
#include <stdarg.h>
#include <math.h>
#include <time.h>
#include <unistd.h>
#include <dirent.h>
#include <pthread.h>
#include <dlfcn.h>
#include <sys/stat.h>
#include <limits.h>
#include <ctype.h>
#include <errno.h>
#include <SDL2/SDL.h>

/* ---- calling-convention / compiler macros (no-ops on Linux) ---- */
#ifndef WINAPI
#define WINAPI
#endif
#ifndef CALLBACK
#define CALLBACK
#endif
#ifndef APIENTRY
#define APIENTRY
#endif
#ifndef PASCAL
#define PASCAL
#endif
#define __stdcall
#define __cdecl
#define __fastcall
#define _cdecl
#define __declspec(x)
#define FAR
#define near
#define far

typedef int64_t __int64;

/* ---- basic types (Win32 sizes) ---- */
typedef unsigned char BYTE;
typedef unsigned short WORD;
typedef uint32_t DWORD;
typedef int32_t LONG;
typedef uint32_t ULONG;
typedef uint16_t USHORT;
typedef uint64_t DWORDLONG;
typedef uint64_t ULONGLONG;
typedef int BOOL;
typedef unsigned int UINT;
typedef uintptr_t WPARAM;
typedef intptr_t LPARAM;
typedef intptr_t LRESULT;
typedef size_t SIZE_T;
typedef uintptr_t UINT_PTR;
typedef void* HANDLE;
typedef HANDLE HRGN;
typedef char CHAR;
typedef unsigned char byte;
typedef short SHORT;
typedef DWORD COLORREF;
typedef DWORD* LPDWORD;
typedef UINT* PUINT;
typedef void* LPVOID;
typedef const void* LPCVOID;
typedef char* LPSTR;
typedef const char* LPCSTR;
typedef unsigned char* LPBYTE;
typedef wchar_t* LPWSTR;
typedef const wchar_t* LPCWSTR;
typedef HANDLE HINSTANCE;
typedef HANDLE HICON;
typedef HANDLE HCURSOR;
typedef HANDLE HBRUSH;
typedef HANDLE HPEN;
typedef HANDLE HFONT;
typedef HANDLE HBITMAP;
typedef HANDLE HGDIOBJ;
typedef HANDLE HMENU;
typedef HANDLE HRAWINPUT;
typedef HANDLE HKL;
typedef void* LPSECURITY_ATTRIBUTES;
typedef void* LPOVERLAPPED;
typedef SDL_Window* HWND;
typedef SDL_GLContext HGLRC;
typedef struct HDC__* HDC;
#ifndef MAX_PATH
#define MAX_PATH 4096
#endif

typedef struct tagSYSTEMTIME {
    WORD wYear;
    WORD wMonth;
    WORD wDayOfWeek;
    WORD wDay;
    WORD wHour;
    WORD wMinute;
    WORD wSecond;
    WORD wMilliseconds;
} SYSTEMTIME;
void GetLocalTime(SYSTEMTIME* lpSystemTime);

#ifndef TRUE
#define TRUE 1
#endif
#ifndef FALSE
#define FALSE 0
#endif
#ifndef NULL
#define NULL 0
#endif

typedef struct tagPOINT { LONG x, y; } POINT;
typedef struct tagSIZE { LONG cx, cy; } SIZE;
typedef struct tagRECT { LONG left, top, right, bottom; } RECT;
typedef const RECT* LPCRECT;
typedef RECT* LPRECT;

typedef struct tagMSG {
    HWND hwnd;
    UINT message;
    WPARAM wParam;
    LPARAM lParam;
    DWORD time;
    POINT pt;
} MSG, *LPMSG;

typedef LRESULT (CALLBACK* WNDPROC)(HWND, UINT, WPARAM, LPARAM);
typedef DWORD (WINAPI* LPTHREAD_START_ROUTINE)(LPVOID);
typedef LONG (WINAPI* LONGPROC)(void);

typedef struct tagWNDCLASS {
    UINT cbSize;
    UINT style;
    WNDPROC lpfnWndProc;
    int cbClsExtra;
    int cbWndExtra;
    HINSTANCE hInstance;
    HICON hIcon;
    HCURSOR hCursor;
    HBRUSH hbrBackground;
    LPCSTR lpszMenuName;
    LPCSTR lpszClassName;
    HICON hIconSm;
} WNDCLASS, *LPWNDCLASS;
typedef WNDCLASS WNDCLASSEX;
typedef WNDCLASS* LPWNDCLASSEX;

typedef struct tagRAWINPUTDEVICE {
    USHORT usUsagePage;
    USHORT usUsage;
    DWORD dwFlags;
    HWND hwndTarget;
} RAWINPUTDEVICE;

typedef struct tagRAWINPUTHEADER {
    DWORD dwType;
    DWORD dwSize;
    HANDLE hDevice;
    WPARAM wParam;
} RAWINPUTHEADER;

typedef struct tagRAWMOUSE {
    USHORT usFlags;
    union {
        ULONG ulButtons;
        struct { USHORT usButtonFlags; USHORT usButtonData; };
    };
    ULONG ulRawButtons;
    LONG lLastX;
    LONG lLastY;
    ULONG ulExtraInformation;
} RAWMOUSE;

typedef struct tagRAWHID {
    DWORD dwSizeHid;
    DWORD dwCount;
    BYTE bRawData[1];
} RAWHID;

typedef struct tagRAWINPUT {
    RAWINPUTHEADER header;
    union {
        RAWMOUSE mouse;
        RAWHID hid;
    } data;
} RAWINPUT, *LPRAWINPUT;

/* DEVMODEA: only the fields the engine touches. */
typedef struct tagDEVMODEA {
    BYTE dmDeviceName[32];
    WORD dmSpecVersion;
    WORD dmDriverVersion;
    WORD dmSize;
    WORD dmDriverExtra;
    DWORD dmFields;
    LONG dmPositionX;
    LONG dmPositionY;
    DWORD dmDisplayOrientation;
    DWORD dmDisplayFixedOutput;
    short dmColor;
    short dmDuplex;
    short dmYResolution;
    short dmTTOption;
    short dmCollate;
    BYTE dmFormName[32];
    WORD dmLogPixels;
    DWORD dmBitsPerPel;
    DWORD dmPelsWidth;
    DWORD dmPelsHeight;
    DWORD dmDisplayFlags;
    DWORD dmDisplayFrequency;
    DWORD dmICMMethod;
    DWORD dmICMIntent;
    DWORD dmMediaType;
    DWORD dmOrientation;
    DWORD dmPaperSize;
    LONG dmPaperLength;
    LONG dmPaperWidth;
    DWORD dmScale;
    DWORD dmCopies;
    DWORD dmDefaultSource;
    DWORD dmPrintQuality;
} DEVMODEA, *LPDEVMODEA;
#define DEVMODE DEVMODEA

#pragma pack(push, 1)
typedef struct tagBITMAPINFOHEADER {
    DWORD biSize;
    LONG biWidth;
    LONG biHeight;
    WORD biPlanes;
    WORD biBitCount;
    DWORD biCompression;
    DWORD biSizeImage;
    LONG biXPelsPerMeter;
    LONG biYPelsPerMeter;
    DWORD biClrUsed;
    DWORD biClrImportant;
} BITMAPINFOHEADER;
#pragma pack(pop)

typedef struct tagRGBQUAD {
    BYTE rgbBlue, rgbGreen, rgbRed, rgbReserved;
} RGBQUAD;

#pragma pack(push, 1)
typedef struct tagBITMAPFILEHEADER {
    WORD bfType;
    DWORD bfSize;
    WORD bfReserved1;
    WORD bfReserved2;
    DWORD bfOffBits;
} BITMAPFILEHEADER;
#pragma pack(pop)

typedef struct tagBITMAPINFO {
    BITMAPINFOHEADER bmiHeader;
    RGBQUAD bmiColors[1];
} BITMAPINFO;

typedef struct tagFILETIME {
    DWORD dwLowDateTime;
    DWORD dwHighDateTime;
} FILETIME;

typedef struct tagBITMAP {
    LONG bmType;
    LONG bmWidth;
    LONG bmHeight;
    LONG bmWidthBytes;
    WORD bmPlanes;
    WORD bmBitsPixel;
    LPVOID bmBits;
} BITMAP;

typedef struct tagPAINTSTRUCT {
    HDC hdc;
    BOOL fErase;
    RECT rcPaint;
    BOOL fRestore;
    BOOL fIncUpdate;
    BYTE rgbReserved[32];
} PAINTSTRUCT;

#define WIN32_FIND_DATA WIN32_FIND_DATAA
typedef struct tagWIN32_FIND_DATAA {
    DWORD dwFileAttributes;
    FILETIME ftCreationTime;
    FILETIME ftLastAccessTime;
    FILETIME ftLastWriteTime;
    DWORD nFileSizeHigh;
    DWORD nFileSizeLow;
    DWORD dwReserved0;
    DWORD dwReserved1;
    CHAR cFileName[MAX_PATH];
    CHAR cAlternateFileName[14];
} WIN32_FIND_DATAA, *LPWIN32_FIND_DATAA;
typedef WIN32_FIND_DATAA* LPWIN32_FIND_DATA;

typedef struct tagPIXELFORMATDESCRIPTOR {
    WORD nSize;
    WORD nVersion;
    DWORD dwFlags;
    BYTE iPixelType;
    BYTE cColorBits;
    BYTE cRedBits;
    BYTE cRedShift;
    BYTE cGreenBits;
    BYTE cGreenShift;
    BYTE cBlueBits;
    BYTE cBlueShift;
    BYTE cAlphaBits;
    BYTE cAlphaShift;
    BYTE cAccumBits;
    BYTE cAccumRedBits;
    BYTE cAccumGreenBits;
    BYTE cAccumBlueBits;
    BYTE cAccumAlphaBits;
    BYTE cDepthBits;
    BYTE cStencilBits;
    BYTE cAuxBuffers;
    BYTE iLayerType;
    BYTE bReserved;
    DWORD dwLayerMask;
    DWORD dwVisibleMask;
    DWORD dwDamageMask;
} PIXELFORMATDESCRIPTOR, *LPPIXELFORMATDESCRIPTOR;

/* Minimal DirectDraw surface (types only; the GL build never uses
 * DirectDraw at runtime, but headers declare globals of these types
 * and CE_Interface::WaitRetrace calls one method). */
typedef int32_t HRESULT;
#ifndef DD_OK
#define DD_OK 0
#endif
struct IDirectDraw {
    HRESULT GetVerticalBlankStatus(BOOL* pb);
    HRESULT SetCooperativeLevel(HWND, DWORD);
    HRESULT SetDisplayMode(DWORD, DWORD, DWORD, DWORD, DWORD);
    HRESULT CreateSurface(void*, void**, void*);
    HRESULT RestoreAllSurfaces();
};
typedef IDirectDraw* LPDIRECTDRAW;
struct IDirectDraw2 {
    HRESULT GetVerticalBlankStatus(BOOL* pb);
    HRESULT SetCooperativeLevel(HWND, DWORD);
    HRESULT SetDisplayMode(DWORD, DWORD, DWORD, DWORD, DWORD);
};
typedef IDirectDraw2* LPDIRECTDRAW2;
struct IDirectDrawSurface;
typedef IDirectDrawSurface* LPDIRECTDRAWSURFACE;
typedef IDirectDrawSurface* LPDIRECTDRAWSURFACE2;
struct IDirectDrawSurface2;
typedef IDirectDrawSurface2* LPDIRECTDRAWSURFACE3;
struct IDirectDrawClipper;
typedef IDirectDrawClipper* LPDIRECTDRAWCLIPPER;

/* GDI handle (opaque to game code; defined in wincompat.cpp). */
typedef struct HDC__ HDC___, *HDC;

/* ---- constants ---- */
#define MAX_PATH 4096
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)
#define INVALID_FILE_ATTRIBUTES ((DWORD)0xFFFFFFFF)

#define GENERIC_READ 0x80000000UL
#define GENERIC_WRITE 0x40000000UL
#define FILE_SHARE_READ 0x00000001UL
#define FILE_SHARE_WRITE 0x00000002UL
#define CREATE_NEW 1
#define CREATE_ALWAYS 2
#define OPEN_EXISTING 3
#define OPEN_ALWAYS 4
#define TRUNCATE_EXISTING 5
#define FILE_ATTRIBUTE_NORMAL 0x00000080UL
#define FILE_ATTRIBUTE_DIRECTORY 0x00000010UL
#define FILE_ATTRIBUTE_ARCHIVE 0x00000020UL
#define FILE_ATTRIBUTE_READONLY 0x00000001UL
#define FILE_BEGIN 0
#define FILE_CURRENT 1
#define FILE_END 2

#define HEAP_ZERO_MEMORY 0x00000008UL
#define HEAP_NO_SERIALIZE 0x00000001UL

#define ERROR_SUCCESS 0
#define ERROR_FILE_NOT_FOUND 2
#define ERROR_PATH_NOT_FOUND 3
#define ERROR_ACCESS_DENIED 5
#define ERROR_INVALID_HANDLE 6

#define VK_LBUTTON 0x01
#define VK_RBUTTON 0x02
#define VK_CANCEL 0x03
#define VK_MBUTTON 0x04
#define VK_XBUTTON1 0x05
#define VK_XBUTTON2 0x06
#define VK_BACK 0x08
#define VK_TAB 0x09
#define VK_CLEAR 0x0C
#define VK_RETURN 0x0D
#define VK_SHIFT 0x10
#define VK_CONTROL 0x11
#define VK_MENU 0x12
#define VK_PAUSE 0x13
#define VK_CAPITAL 0x14
#define VK_KANA 0x15
#define VK_HANGUL 0x15
#define VK_JUNJA 0x17
#define VK_FINAL 0x18
#define VK_HANJA 0x19
#define VK_ESCAPE 0x1B
#define VK_CONVERT 0x1C
#define VK_NONCONVERT 0x1D
#define VK_ACCEPT 0x1E
#define VK_MODECHANGE 0x1F
#define VK_SPACE 0x20
#define VK_PRIOR 0x21
#define VK_NEXT 0x22
#define VK_END 0x23
#define VK_HOME 0x24
#define VK_LEFT 0x25
#define VK_UP 0x26
#define VK_RIGHT 0x27
#define VK_DOWN 0x28
#define VK_SELECT 0x29
#define VK_PRINT 0x2A
#define VK_EXECUTE 0x2B
#define VK_SNAPSHOT 0x2C
#define VK_INSERT 0x2D
#define VK_DELETE 0x2E
#define VK_HELP 0x2F
#define VK_LWIN 0x5B
#define VK_RWIN 0x5C
#define VK_APPS 0x5D
#define VK_NUMPAD0 0x60
#define VK_NUMPAD1 0x61
#define VK_NUMPAD2 0x62
#define VK_NUMPAD3 0x63
#define VK_NUMPAD4 0x64
#define VK_NUMPAD5 0x65
#define VK_NUMPAD6 0x66
#define VK_NUMPAD7 0x67
#define VK_NUMPAD8 0x68
#define VK_NUMPAD9 0x69
#define VK_MULTIPLY 0x6A
#define VK_ADD 0x6B
#define VK_SEPARATOR 0x6C
#define VK_SUBTRACT 0x6D
#define VK_DECIMAL 0x6E
#define VK_DIVIDE 0x6F
#define VK_F1 0x70
#define VK_F2 0x71
#define VK_F3 0x72
#define VK_F4 0x73
#define VK_F5 0x74
#define VK_F6 0x75
#define VK_F7 0x76
#define VK_F8 0x77
#define VK_F9 0x78
#define VK_F10 0x79
#define VK_F11 0x7A
#define VK_F12 0x7B
#define VK_F13 0x7C
#define VK_F14 0x7D
#define VK_F15 0x7E
#define VK_F16 0x7F
#define VK_F17 0x80
#define VK_F18 0x81
#define VK_F19 0x82
#define VK_F20 0x83
#define VK_F21 0x84
#define VK_F22 0x85
#define VK_F23 0x86
#define VK_F24 0x87
#define VK_NUMLOCK 0x90
#define VK_SCROLL 0x91
#define VK_LSHIFT 0xA0
#define VK_RSHIFT 0xA1
#define VK_LCONTROL 0xA2
#define VK_RCONTROL 0xA3
#define VK_LMENU 0xA4
#define VK_RMENU 0xA5
#define VK_OEM_1 0xBA
#define VK_OEM_PLUS 0xBB
#define VK_OEM_COMMA 0xBC
#define VK_OEM_MINUS 0xBD
#define VK_OEM_PERIOD 0xBE
#define VK_OEM_2 0xBF
#define VK_OEM_3 0xC0
#define VK_OEM_4 0xDB
#define VK_OEM_5 0xDC
#define VK_OEM_6 0xDD
#define VK_OEM_7 0xDE
#define VK_OEM_8 0xDF

#define WM_NULL 0x0000
#define WM_CREATE 0x0001
#define WM_DESTROY 0x0002
#define WM_MOVE 0x0003
#define WM_SIZE 0x0005
#define WM_ACTIVATE 0x0006
#define WA_INACTIVE 0
#define WA_ACTIVE 1
#define WA_CLICKACTIVE 2
#define WM_SETFOCUS 0x0007
#define WM_KILLFOCUS 0x0008
#define WM_ENABLE 0x000A
#define WM_PAINT 0x000F
#define WM_CLOSE 0x0010
#define WM_QUIT 0x0012
#define WM_ERASEBKGND 0x0014
#define WM_SHOWWINDOW 0x0018
#define WM_ACTIVATEAPP 0x001C
#define WM_SETCURSOR 0x0020
#define WM_TIMER 0x0113
#define WM_SYSCOMMAND 0x0112
#define WM_KEYDOWN 0x0100
#define WM_KEYUP 0x0101
#define WM_CHAR 0x0102
#define WM_SYSKEYDOWN 0x0104
#define WM_SYSKEYUP 0x0105
#define WM_SYSCHAR 0x0106
#define WM_COMMAND 0x0111
#define WM_INITDIALOG 0x0110
#define WM_LBUTTONDOWN 0x0201
#define WM_LBUTTONUP 0x0202
#define WM_LBUTTONDBLCLK 0x0203
#define WM_RBUTTONDOWN 0x0204
#define WM_RBUTTONUP 0x0205
#define WM_RBUTTONDBLCLK 0x0206
#define WM_MBUTTONDOWN 0x0207
#define WM_MBUTTONUP 0x0208
#define WM_MOUSEMOVE 0x0200
#define WM_MOUSEWHEEL 0x020A
#define WM_INPUT 0x00FF
#define WM_USER 0x0400
#define PM_NOREMOVE 0x0000
#define PM_REMOVE 0x0001
#define PM_NOYIELD 0x0002
#define CW_USEDEFAULT ((int)0x80000000)
#define ERROR_NO_MORE_FILES 18
#define SIZE_RESTORED 0
#define SIZE_MINIMIZED 1
#define SIZE_MAXIMIZED 2
#define DT_TOP 0x00000000
#define DT_LEFT 0x00000000
#define DT_CENTER 0x00000001
#define DT_RIGHT 0x00000002
#define DT_VCENTER 0x00000004
#define DT_SINGLELINE 0x00000020
#define DT_WORDBREAK 0x00000010
#define DT_CALCRECT 0x00000400

#define MK_LBUTTON 0x0001
#define MK_RBUTTON 0x0002
#define MK_SHIFT 0x0004
#define MK_CONTROL 0x0008
#define MK_MBUTTON 0x0010

#define CS_VREDRAW 0x0001
#define CS_HREDRAW 0x0002
#define CS_OWNDC 0x0020
#define CS_DBLCLKS 0x0008

#define WS_VISIBLE 0x10000000L
#define WS_POPUP 0x80000000L
#define WS_SYSMENU 0x00080000L
#define WS_CAPTION 0x00C00000L
#define WS_OVERLAPPEDWINDOW 0x00CF0000L
#define WS_CHILD 0x40000000L

#define SW_HIDE 0
#define SW_SHOW 5
#define SW_SHOWNOACTIVATE 4
#define SW_SHOWNORMAL 1
#define SWP_NOSIZE 0x0001
#define SWP_NOMOVE 0x0002
#define SWP_NOZORDER 0x0004
#define SWP_SHOWWINDOW 0x0040
#define SWP_HIDEWINDOW 0x0080
#define SWP_NOACTIVATE 0x0010
#define HWND_TOP ((HWND)0)
#define HWND_BOTTOM ((HWND)1)
#define HWND_TOPMOST ((HWND)(intptr_t)-1)
#define HWND_NOTOPMOST ((HWND)(intptr_t)-2)

#define SM_CXSCREEN 0
#define SM_CYSCREEN 1
#define SM_CXFULLSCREEN 16
#define SM_CYFULLSCREEN 17
#define SM_CXMINTRACK 34
#define SM_CYMINTRACK 35

#define MB_OK 0x00000000L
#define MB_ICONERROR 0x00000010L
#define MB_ICONEXCLAMATION 0x00000030L
#define MB_ICONHAND 0x00000010L
#define MB_SYSTEMMODAL 0x00001000L
#define MB_TASKMODAL 0x00002000L
#define IDOK 1
#define IDCANCEL 2

#define IDC_ARROW ((LPCSTR)(intptr_t)32512)
#define IDI_APPLICATION ((LPCSTR)(intptr_t)32512)

#define CDS_FULLSCREEN 0x00000004UL
#define DISP_CHANGE_SUCCESSFUL 0

#define RID_INPUT 0x10000003U
#define RIM_TYPEMOUSE 0
#define RIM_TYPEKEYBOARD 1
#define RIM_TYPEHID 2
#define MOUSE_MOVE_RELATIVE 0
#define MOUSE_MOVE_ABSOLUTE 0x0001
#define RIDEV_INPUTSINK 0x00000100UL

#define DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 ((HANDLE)(intptr_t)-4)

#define BLACK_BRUSH 4
#define NULL_BRUSH 5
#define WHITE_BRUSH 0
#define BLACK_PEN 7
#define WHITE_PEN 6
#define NULL_PEN 8
#define PS_SOLID 0
#define PATCOPY 0x00F00021UL
#define PATINVERT 0x00550009UL
#define WAVE_FORMAT_PCM 1
#define MB_ICONINFORMATION 0x40L
#define TEXT(x) x
#define _TEXT(x) x
#define TRANSPARENT 1
#define OPAQUE 2
#define SRCCOPY 0x00CC0020
#define SRCPAINT 0x00EE0080
#define DSTCOPY 0x00AA0022
#define BI_RGB 0
#define DIB_RGB_COLORS 0
#define DIB_PAL_COLORS 1
#define ANSI_CHARSET 0
#define RUSSIAN_CHARSET 204
#define OUT_DEFAULT_PRECIS 0
#define CLIP_DEFAULT_PRECIS 0
#define DEFAULT_QUALITY 0
#define DEFAULT_PITCH 0
#define FF_SWISS 32
#define FW_NORMAL 400
#define FW_BOLD 700

#define PFD_DRAW_TO_WINDOW 0x00000004
#define PFD_SUPPORT_OPENGL 0x00000020
#define PFD_DOUBLEBUFFER 0x00000001
#define PFD_TYPE_RGBA 0
#define PFD_MAIN_PLANE 0
#define DM_PELSWIDTH 0x00100000UL
#define DM_PELSHEIGHT 0x00200000UL

#define NORMAL_PRIORITY_CLASS 0x20
#define IDLE_PRIORITY_CLASS 0x40
#define HIGH_PRIORITY_CLASS 0x80
#define THREAD_PRIORITY_HIGHEST 2

#define WAIT_OBJECT_0 0
#define INFINITE 0xFFFFFFFFUL

/* ---- macros (after system headers) ---- */
#define LOWORD(l) ((WORD)((LPARAM)(l) & 0xffff))
#define HIWORD(l) ((WORD)(((LPARAM)(l) >> 16) & 0xffff))
#define LOVOID(l) ((WORD)(l))
#define MAKELPARAM(wLow, wHigh) ((LPARAM)(((WORD)((wHigh) & 0xffff)) << 16 | ((WORD)((wLow) & 0xffff))))
#define MAKEWPARAM(wLow, wHigh) ((WPARAM)(((WORD)((wHigh) & 0xffff)) << 16 | ((WORD)((wLow) & 0xffff))))
#define RGB(r, g, b) ((uint32_t)(((BYTE)(r)) | (((WORD)(BYTE)(g)) << 8) | (((DWORD)(BYTE)(b)) << 16)))
#define ZeroMemory(p, n) memset((p), 0, (n))
#define FillMemory(p, n, v) memset((p), (v), (n))
#define CopyMemory(d, s, n) memcpy((d), (s), (n))
#define MoveMemory(d, s, n) memmove((d), (s), (n))
/* MSVC-style min/max as templates (macros would break libstdc++). */
#include <type_traits>
template <typename A, typename B>
static inline typename std::common_type<A, B>::type min(A a, B b)
{
    typename std::common_type<A, B>::type r = (a < b) ? (typename std::common_type<A, B>::type)a : (typename std::common_type<A, B>::type)b;
    return r;
}
template <typename A, typename B>
static inline typename std::common_type<A, B>::type max(A a, B b)
{
    typename std::common_type<A, B>::type r = (a > b) ? (typename std::common_type<A, B>::type)a : (typename std::common_type<A, B>::type)b;
    return r;
}
#define stricmp strcasecmp
#define strnicmp strncasecmp
#define _stricmp strcasecmp
#define _strnicmp strncasecmp
#define _strdup strdup
#define lstrcpy strcpy
#define lstrcpyn strncpy
#define lstrcat strcat
#define lstrlen strlen
#define lstrcmp strcmp
#define lstrcmpi strcasecmp
#define lstrcmpA strcmp
#define lstrcmpiA strcasecmp
#define lstrcpyA strcpy
#define lstrcatA strcat
#define lstrlenA strlen

/* ---- globals provided by the shim ---- */
extern int __argc;
extern char** __argv;

/* ---- dynamic loading (dlopen; A_SOFT names map to the native backend) ---- */
typedef void* FARPROC;
HINSTANCE LoadLibraryA(LPCSTR lpLibFileName);
#define LoadLibrary LoadLibraryA
FARPROC GetProcAddress(HINSTANCE hModule, LPCSTR lpProcName);
BOOL FreeLibrary(HINSTANCE hLibModule);

/* ---- file IO ---- */
HANDLE CreateFileA(LPCSTR lpFileName, DWORD dwDesiredAccess, DWORD dwShareMode,
                   void* lpSecurityAttributes, DWORD dwCreateDisposition,
                   DWORD dwFlagsAndAttributes, HANDLE hTemplateFile);
#define CreateFile CreateFileA
BOOL ReadFile(HANDLE hFile, LPVOID lpBuffer, DWORD nNumberOfBytesToRead,
              LPDWORD lpNumberOfBytesRead, void* lpOverlapped);
BOOL WriteFile(HANDLE hFile, LPCVOID lpBuffer, DWORD nNumberOfBytesToWrite,
               LPDWORD lpNumberOfBytesWritten, void* lpOverlapped);
DWORD SetFilePointer(HANDLE hFile, LONG lDistanceToMove, LONG* lpDistanceToMoveHigh, DWORD dwMoveMethod);
DWORD GetFileSize(HANDLE hFile, DWORD* lpFileSizeHigh);
BOOL CloseHandle(HANDLE hObject);
DWORD GetFileAttributesA(LPCSTR lpFileName);
BOOL DeleteFileA(LPCSTR lpFileName);
#define DeleteFile DeleteFileA
HANDLE FindFirstFileA(LPCSTR lpFileName, void* lpFindFileData);
#define FindFirstFile FindFirstFileA
BOOL FindNextFileA(HANDLE hFindFile, void* lpFindFileData);
#define FindNextFile FindNextFileA
BOOL FindClose(HANDLE hFindFile);

/* ---- heap ---- */
HANDLE GetProcessHeap(void);
HANDLE HeapCreate(DWORD flOptions, SIZE_T dwInitialSize, SIZE_T dwMaximumSize);
LPVOID HeapAlloc(HANDLE hHeap, DWORD dwFlags, SIZE_T dwBytes);
BOOL HeapFree(HANDLE hHeap, DWORD dwFlags, LPVOID lpMem);
SIZE_T HeapSize(HANDLE hHeap, DWORD dwFlags, LPCVOID mem);

/* ---- time / threads / sync ---- */
DWORD timeGetTime(void);
DWORD GetTickCount(void);
void Sleep(DWORD dwMilliseconds);
typedef unsigned(__stdcall* _beginthread_proc_t)(void*);
uintptr_t _beginthread(void (*start)(void*), unsigned stack_size, void* arg);
uintptr_t _beginthreadex(void* security, unsigned stack_size,
                         unsigned (__stdcall* start)(void*), void* arg,
                         unsigned initflag, unsigned* thrdaddr);
HANDLE CreateThread(void* lpThreadAttributes, SIZE_T dwStackSize,
                    LPTHREAD_START_ROUTINE lpStartAddress, LPVOID lpParameter,
                    DWORD dwCreationFlags, LPDWORD lpThreadId);
BOOL TerminateThread(HANDLE hThread, DWORD dwExitCode);
BOOL SetThreadPriority(HANDLE hThread, int nPriority);
HANDLE GetCurrentProcess(void);
DWORD GetCurrentThreadId(void);
BOOL SetPriorityClass(HANDLE hProcess, DWORD dwPriorityClass);
LONG InterlockedIncrement(volatile LONG* lpAddend);
LONG InterlockedDecrement(volatile LONG* lpAddend);
LONG InterlockedExchange(volatile LONG* lpTarget, LONG value);
LONG InterlockedCompareExchange(volatile LONG* dest, LONG exchange, LONG comparand);

/* ---- window / messages ---- */
HWND GetActiveWindow(void);
HWND GetForegroundWindow(void);
BOOL SetForegroundWindow(HWND hWnd);
BOOL AttachThreadInput(DWORD idAttach, DWORD idAttachTo, BOOL fAttach);
BOOL RegisterClassA(const WNDCLASS* lpWndClass);
#define RegisterClass RegisterClassA
BOOL RegisterClassExA(const WNDCLASSEX* lpWnxClass);
#define RegisterClassEx RegisterClassExA
HWND CreateWindowExA(DWORD dwExStyle, LPCSTR lpClassName, LPCSTR lpWindowName,
                     DWORD dwStyle, int X, int Y, int nWidth, int nHeight,
                     HWND hWndParent, HMENU hMenu, HINSTANCE hInstance, LPVOID lpParam);
#define CreateWindowEx CreateWindowExA
HWND CreateWindowA(LPCSTR lpClassName, LPCSTR lpWindowName,
                   DWORD dwStyle, int X, int Y, int nWidth, int nHeight,
                   HWND hWndParent, HMENU hMenu, HINSTANCE hInstance, LPVOID lpParam);
#define CreateWindow CreateWindowA
BOOL DestroyWindow(HWND hWnd);
BOOL ShowWindow(HWND hWnd, int nCmdShow);
BOOL UpdateWindow(HWND hWnd);
BOOL SetWindowPos(HWND hWnd, HWND hWndInsertAfter, int X, int Y, int cx, int cy, UINT uFlags);
BOOL GetWindowRect(HWND hWnd, LPRECT lpRect);
BOOL GetClientRect(HWND hWnd, LPRECT lpRect);
BOOL ClientToScreen(HWND hWnd, POINT* lpPoint);
BOOL ScreenToClient(HWND hWnd, POINT* lpPoint);
BOOL SetFocus(HWND hWnd);
BOOL EnableWindow(HWND hWnd, BOOL bEnable);
BOOL IsWindow(HWND hWnd);
int GetSystemMetrics(int nIndex);
LONG ChangeDisplaySettingsA(DEVMODEA* lpDevMode, DWORD dwFlags);
#define ChangeDisplaySettings ChangeDisplaySettingsA
BOOL PostQuitMessage(int nExitCode);
BOOL PeekMessageA(LPMSG lpMsg, HWND hWnd, UINT wMsgFilterMin, UINT wMsgFilterMax, UINT wRemoveMsg);
#define PeekMessage PeekMessageA
BOOL GetMessageA(LPMSG lpMsg, HWND hWnd, UINT wMsgFilterMin, UINT wMsgFilterMax);
#define GetMessage GetMessageA
BOOL TranslateMessage(const MSG* lpMsg);
LRESULT DispatchMessageA(const MSG* lpMsg);
#define DispatchMessage DispatchMessageA
LRESULT DefWindowProcA(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam);
#define DefWindowProc DefWindowProcA
BOOL PostMessageA(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam);
#define PostMessage PostMessageA
LRESULT SendMessageA(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam);
#define SendMessage SendMessageA
UINT_PTR SetTimer(HWND hWnd, UINT_PTR nIDEvent, UINT uElapse, void* lpTimerFunc);
BOOL KillTimer(HWND hWnd, UINT_PTR uIDEvent);
BOOL InvalidateRect(HWND hWnd, const RECT* lpRect, BOOL bErase);
BOOL RedrawWindow(HWND hWnd, const RECT* lprcUpdate, HRGN hrgnUpdate, UINT flags);

/* ---- input ---- */
BOOL GetKeyboardState(LPBYTE lpKeyState);
SHORT GetKeyState(int nVirtKey);
SHORT GetAsyncKeyState(int vKey);
int ToUnicodeEx(UINT wVirtKey, UINT wScanCode, const BYTE* lpKeyState, LPWSTR pwszBuff, int cchBuff, UINT wFlags, HKL dwhkl);
UINT MapVirtualKeyA(UINT uCode, UINT uMapType);
#define MapVirtualKey MapVirtualKeyA
BOOL GetCursorPos(POINT* lpPoint);
BOOL SetCursorPos(int X, int Y);
int ShowCursor(BOOL bShow);
HCURSOR LoadCursorA(HINSTANCE hInstance, LPCSTR lpCursorName);
#define LoadCursor LoadCursorA
HCURSOR SetCursor(HCURSOR hCursor);
BOOL ClipCursor(const RECT* lpRect);
BOOL RegisterRawInputDevices(const RAWINPUTDEVICE* pRawInputDevices, UINT uiNumDevices, UINT cbSize);
UINT GetRawInputData(HRAWINPUT hRawInput, UINT uiCommand, LPVOID pData, PUINT pcbSize, UINT cbSizeHeader);

/* ---- GDI ---- */
HDC GetDC(HWND hWnd);
HDC GetDCEx(HWND hWnd, void* hrgnClip, DWORD flags);
int ReleaseDC(HWND hWnd, HDC hDC);
HDC CreateCompatibleDC(HDC hDC);
BOOL DeleteDC(HDC hDC);
HGDIOBJ SelectObject(HDC hDC, HGDIOBJ h);
BOOL DeleteObject(HGDIOBJ ho);
HFONT CreateFontA(int cHeight, int cWidth, int cEscapement, int cOrientation, int cWeight,
                  DWORD fdwItalic, DWORD fdwUnderline, DWORD fdwStrikeOut, DWORD fdwCharSet,
                  DWORD fdwOutputPrecision, DWORD fdwClipPrecision, DWORD fdwQuality,
                  DWORD fdwPitchAndFamily, LPCSTR lpszFace);
#define CreateFont CreateFontA
HGDIOBJ GetStockObject(int fnObject);
COLORREF SetTextColor(HDC hDC, COLORREF color);
COLORREF SetBkColor(HDC hDC, COLORREF color);
int SetBkMode(HDC hDC, int mode);
BOOL TextOutA(HDC hDC, int nXStart, int nYStart, LPCSTR lpString, int cchString);
#define TextOut TextOutA
BOOL GetTextExtentPointA(HDC hDC, LPCSTR lpString, int cchString, SIZE* lpSize);
#define GetTextExtentPoint GetTextExtentPointA
HBITMAP CreateDIBSection(HDC hDC, const BITMAPINFO* pbmi, UINT usage, void** ppvBits, HANDLE hSection, DWORD offset);
BOOL BitBlt(HDC hdcDest, int xDest, int yDest, int w, int h, HDC hdcSrc, int xSrc, int ySrc, DWORD rop);
BOOL StretchBlt(HDC hdcDest, int xDest, int yDest, int wDest, int hDest, HDC hdcSrc, int xSrc, int ySrc, int wSrc, int hSrc, DWORD rop);
HBRUSH CreateSolidBrush(COLORREF color);
BOOL FillRect(HDC hDC, const RECT* lprc, HBRUSH hbr);
BOOL Rectangle(HDC hDC, int left, int top, int right, int bottom);
BOOL FrameRect(HDC hDC, const RECT* lprc, HBRUSH hbr);
int DrawTextA(HDC hDC, LPCSTR lpchText, int cchText, RECT* lprc, UINT format);
#define DrawText DrawTextA
HDC BeginPaint(HWND hWnd, PAINTSTRUCT* lpPaint);
BOOL EndPaint(HWND hWnd, const PAINTSTRUCT* lpPaint);
HBITMAP CreateCompatibleBitmap(HDC hDC, int nWidth, int nHeight);
HPEN CreatePen(int fnPenStyle, int nWidth, COLORREF crColor);
BOOL MoveToEx(HDC hDC, int X, int Y, POINT* lpPoint);
BOOL LineTo(HDC hDC, int nXEnd, int nYEnd);
BOOL PatBlt(HDC hDC, int nXLeft, int nYLeft, int nWidth, int nHeight, DWORD dwRop);
DWORD GetEnvironmentVariableA(LPCSTR lpName, LPSTR lpBuffer, DWORD nSize);
#define GetEnvironmentVariable GetEnvironmentVariableA
HINSTANCE ShellExecuteA(HWND hwnd, LPCSTR lpOperation, LPCSTR lpFile, LPCSTR lpParameters, LPCSTR lpDirectory, int nShowCmd);
#define ShellExecute ShellExecuteA
int GetObjectA(HGDIOBJ h, int cBuffer, LPVOID lpvObject);
#define GetObject GetObjectA
HICON LoadIconA(HINSTANCE hInstance, LPCSTR lpIconName);
#define LoadIcon LoadIconA
HBITMAP LoadImageA(HINSTANCE hInstance, LPCSTR lpszPath, UINT type, int cx, int cy, UINT fuLoad);
#define LoadImage LoadImageA

typedef intptr_t INT_PTR;
typedef uintptr_t DWORD_PTR;
typedef INT_PTR (CALLBACK* DLGPROC)(HWND, UINT, WPARAM, LPARAM);
#define MAKEINTRESOURCE(i) ((LPCSTR)(intptr_t)(i))
#define WM_NCCREATE 0x0081
#define WHEEL_DELTA 120
#define GWL_STYLE (-16)
#define COLOR_WINDOW 5
#define WS_MINIMIZEBOX 0x00020000L
#define WS_MAXIMIZEBOX 0x00010000L
#define HWND_DESKTOP ((HWND)0)
#define SW_MINIMIZED 2
#define SW_SHOWMINIMIZED 2
#define SW_MAXIMIZE 3
#define SW_SHOWMAXIMIZED 3
#define SW_MINIMIZE 6
#define SW_RESTORE 9
#define MAPVK_VK_TO_VSC 0
#define MAPVK_VSC_TO_VK 1
#define MAPVK_VK_TO_CHAR 2
#define WAIT_FAILED 0xFFFFFFFFUL
#define WAIT_TIMEOUT 258UL
#define STILL_ACTIVE 259UL

typedef struct tagSTARTUPINFOA {
    DWORD cb;
    LPSTR lpReserved;
    LPSTR lpDesktop;
    LPSTR lpTitle;
    DWORD dwX, dwY, dwXSize, dwYSize, dwXCountChars, dwYCountChars, dwFillAttribute, dwFlags;
    WORD wShowWindow;
    WORD cbReserved2;
    LPVOID lpReserved2;
    HANDLE hStdInput, hStdOutput, hStdError;
} STARTUPINFOA, *LPSTARTUPINFOA;
#define STARTUPINFO STARTUPINFOA
#define LPSTARTUPINFO LPSTARTUPINFOA

typedef struct tagPROCESS_INFORMATION {
    HANDLE hProcess;
    HANDLE hThread;
    DWORD dwProcessId;
    DWORD dwThreadId;
} PROCESS_INFORMATION, *LPPROCESS_INFORMATION;

typedef struct tagWAVEFORMATEX {
    WORD wFormatTag;
    WORD nChannels;
    DWORD nSamplesPerSec;
    DWORD nAvgBytesPerSec;
    WORD nBlockAlign;
    WORD wBitsPerSample;
    WORD cbSize;
} WAVEFORMATEX;

typedef struct tagWAVEOUTCAPSA {
    WORD wMid;
    WORD wPid;
    WORD vDriverVersion;
    CHAR szPname[32];
    DWORD dwFormats;
    WORD wChannels;
    WORD wPad1;
    DWORD dwSupport;
    DWORD dwReserved1;
} WAVEOUTCAPSA, *LPWAVEOUTCAPSA;
#define WAVEOUTCAPS WAVEOUTCAPSA
typedef HANDLE HWAVEOUT;
typedef UINT MMRESULT;
#define MMSYSERR_NOERROR 0
#define WAVE_MAPPER ((UINT)-1)
#define CALLBACK_EVENT 0x00050000UL
#define CALLBACK_FUNCTION 0x00030000UL
#define WAVE_FORMAT_QUERY 0x0001
#define WAVE_FORMAT_1M08 0x00000001
#define WAVE_FORMAT_1M16 0x00000002
#define WAVE_FORMAT_1S08 0x00000004
#define WAVE_FORMAT_1S16 0x00000008
#define WAVE_FORMAT_2M08 0x00000010
#define WAVE_FORMAT_2M16 0x00000020
#define WAVE_FORMAT_2S08 0x00000040
#define WAVE_FORMAT_2S16 0x00000080
#define WAVE_FORMAT_4M08 0x00000100
#define WAVE_FORMAT_4M16 0x00000200
#define WAVE_FORMAT_4S08 0x00000400
#define WAVE_FORMAT_4S16 0x00000800
#define WAVECAPS_VOLUME 0x0001
#define WAVECAPS_PITCH 0x0002
#define WAVECAPS_PLAYBACKRATE 0x0004
#define WAVECAPS_SYNC 0x0008
#define WAVECAPS_SAMPLEACCURATE 0x0020
#define WAVECAPS_LRVOLUME 0x0080

/* ---- misc ---- */
int MessageBoxA(HWND hWnd, LPCSTR lpText, LPCSTR lpCaption, UINT uType);
#define MessageBox MessageBoxA
DWORD GetModuleFileNameA(HINSTANCE hModule, LPSTR lpFilename, DWORD nSize);
#define GetModuleFileName GetModuleFileNameA
BOOL SetCurrentDirectoryA(LPCSTR lpPathName);
#define SetCurrentDirectory SetCurrentDirectoryA
DWORD GetCurrentDirectoryA(DWORD nBufferLength, LPSTR lpBuffer);
#define GetCurrentDirectory GetCurrentDirectoryA
DWORD GetLastError(void);
void SetLastError(DWORD dwErrCode);
int wsprintfA(LPSTR lpOut, LPCSTR lpFmt, ...);
#define wsprintf wsprintfA
void ExitProcess(UINT uExitCode);
BOOL TerminateProcess(HANDLE hProcess, UINT uExitCode);
int MulDiv(int nNumber, int nNumerator, int nDenominator);
BOOL SetProcessDpiAwarenessContext(HANDLE value);
BOOL CreateProcessA(LPCSTR lpApplicationName, LPSTR lpCommandLine, void* lpProcessAttributes,
                    void* lpThreadAttributes, BOOL bInheritHandles, DWORD dwCreationFlags,
                    void* lpEnvironment, LPCSTR lpCurrentDirectory,
                    LPSTARTUPINFOA lpStartupInfo, LPPROCESS_INFORMATION lpProcessInformation);
#define CreateProcess CreateProcessA
DWORD WaitForSingleObject(HANDLE hHandle, DWORD dwMilliseconds);
BOOL GetExitCodeProcess(HANDLE hProcess, LPDWORD lpExitCode);
LONG GetWindowLongA(HWND hWnd, int nIndex);
#define GetWindowLong GetWindowLongA
BOOL AdjustWindowRect(LPRECT lpRect, DWORD dwStyle, BOOL bMenu);
BOOL SetWindowTextA(HWND hWnd, LPCSTR lpString);
#define SetWindowText SetWindowTextA
BOOL UnregisterClassA(LPCSTR lpClassName, HINSTANCE hInstance);
#define UnregisterClass UnregisterClassA
INT_PTR DialogBox(HINSTANCE hInstance, LPCSTR lpTemplateName, HWND hWndParent, DLGPROC lpDialogFunc);
BOOL SetDlgItemText(HWND hDlg, int nIDDlgItem, LPCSTR lpString);
BOOL EndDialog(HWND hDlg, INT_PTR nResult);
UINT waveInGetNumDevs(void);
UINT waveOutGetNumDevs(void);
MMRESULT waveOutOpen(HWAVEOUT* phwo, UINT uDeviceID, const WAVEFORMATEX* pwfx, DWORD_PTR dwCallback, DWORD_PTR dwInstance, DWORD fdwOpen);
MMRESULT waveOutClose(HWAVEOUT hwo);
MMRESULT waveOutGetDevCaps(UINT_PTR uDeviceID, LPWAVEOUTCAPSA pwoc, UINT cbwoc);
BOOL InflateRect(LPRECT lprc, int dx, int dy);
DWORD GetWindowThreadProcessId(HWND hWnd, LPDWORD lpdwProcessId);
BOOL BringWindowToTop(HWND hWnd);
BOOL MessageBeep(UINT uType);
HKL GetKeyboardLayout(DWORD idThread);

/* WGL -> SDL_GL (used by CE_RenderGL without source changes). */
BOOL ChoosePixelFormat(HDC hDC, const PIXELFORMATDESCRIPTOR* ppfd);
int SetPixelFormat(HDC hDC, int iPixelFormat, const PIXELFORMATDESCRIPTOR* ppfd);
HGLRC wglCreateContext(HDC hDC);
HGLRC wglGetCurrentContext(void);
BOOL wglMakeCurrent(HDC hDC, HGLRC hglrc);
BOOL wglDeleteContext(HGLRC hglrc);
void* wglGetProcAddress(const char* lpszProc);
BOOL SwapBuffers(HDC hDC);

/* fopen with backslash translation + case-insensitive resolution. */
FILE* linux_fopen(const char* path, const char* mode);
#define fopen linux_fopen

/* Linux fullscreen letterbox helpers (used by CE_RenderGL). */
void WinCompat_SetFullscreen(BOOL on);
void WinCompat_ApplyViewport(int logicalW, int logicalH);

/* Entry point provided by the engine (CE_Hunt.cpp / menu). */
int WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, int nCmdShow);

#endif /* _linux */
#endif /* _WINCOMPAT_WINDOWS_H */
