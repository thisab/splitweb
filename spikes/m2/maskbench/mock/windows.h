/* Host mock of the Win32 subset MASKDEP.EXE uses (study 3.4a.4): enough to run the
 * program's logic on the build machine. Not Windows: GDI is modelled with plain
 * memory surfaces, conversions by truncation and bit replication. See mockgdi.c. */
#ifndef MOCK_WINDOWS_H
#define MOCK_WINDOWS_H
#include <stdarg.h>
#include <stddef.h>

#define __int64 long long
#define WINAPI
#define CALLBACK
#define PASCAL
#define FALSE 0
#define TRUE 1

typedef unsigned long DWORD;
typedef long LONG;
typedef unsigned short WORD;
typedef unsigned char BYTE;
typedef int BOOL;
typedef unsigned int UINT;
typedef DWORD COLORREF;
typedef char *LPSTR;
typedef const char *LPCSTR;
typedef void *HANDLE, *HWND, *HINSTANCE, *HMODULE, *HCURSOR;
typedef struct mock_obj *HGDIOBJ, *HBITMAP, *HBRUSH, *HPALETTE;
typedef struct mock_dc *HDC;
typedef long LRESULT;
typedef unsigned long WPARAM;
typedef long LPARAM;
typedef int (*FARPROC)(void);
typedef LRESULT (*WNDPROC)(HWND, UINT, WPARAM, LPARAM);

typedef struct { long long QuadPart; } LARGE_INTEGER;
typedef struct { BYTE rgbBlue, rgbGreen, rgbRed, rgbReserved; } RGBQUAD;
typedef struct { BYTE peRed, peGreen, peBlue, peFlags; } PALETTEENTRY;
typedef struct {
    DWORD biSize;
    LONG biWidth, biHeight;
    WORD biPlanes, biBitCount;
    DWORD biCompression, biSizeImage;
    LONG biXPelsPerMeter, biYPelsPerMeter;
    DWORD biClrUsed, biClrImportant;
} BITMAPINFOHEADER;
/* the colour table / masks follow the header as DWORDs in this mock (masks, or 0x00RRGGBB) */
typedef struct { BITMAPINFOHEADER bmiHeader; DWORD bmiColors[1]; } BITMAPINFO;
typedef struct { WORD palVersion, palNumEntries; PALETTEENTRY palPalEntry[1]; } LOGPALETTE;
typedef struct { HWND hwnd; UINT message; WPARAM wParam; LPARAM lParam; } MSG;
typedef struct {
    UINT style; WNDPROC lpfnWndProc; int cbClsExtra, cbWndExtra; HINSTANCE hInstance; void *hIcon;
    HCURSOR hCursor; HBRUSH hbrBackground; LPCSTR lpszMenuName, lpszClassName;
} WNDCLASSA;
typedef struct {
    DWORD dwOSVersionInfoSize, dwMajorVersion, dwMinorVersion, dwBuildNumber, dwPlatformId;
    char szCSDVersion[128];
} OSVERSIONINFOA;
typedef struct { DWORD dwLength, dwMemoryLoad, dwTotalPhys, dwAvailPhys; } MEMORYSTATUS;

#define RGB(r, g, b) ((COLORREF)(((BYTE)(r)) | ((DWORD)(BYTE)(g) << 8) | ((DWORD)(BYTE)(b) << 16)))
#define INVALID_HANDLE_VALUE ((HANDLE)(ptrdiff_t)-1)
#define GENERIC_READ 0x80000000UL
#define GENERIC_WRITE 0x40000000UL
#define FILE_SHARE_READ 1
#define CREATE_ALWAYS 2
#define OPEN_EXISTING 3
#define FILE_ATTRIBUTE_NORMAL 0x80
#define BI_RGB 0
#define BI_BITFIELDS 3
#define DIB_RGB_COLORS 0
#define DIB_PAL_COLORS 1
#define PC_NOCOLLAPSE 4
#define CS_OWNDC 0x20
#define SRCCOPY 0x00CC0020UL
#define WHITENESS 0x00FF0062UL
#define BLACKNESS 0x00000042UL
#define BITSPIXEL 12
#define PLANES 14
#define RASTERCAPS 38
#define SIZEPALETTE 104
#define NUMRESERVED 106
#define RC_PALETTE 0x0100
#define SM_CXSCREEN 0
#define SM_CYSCREEN 1
#define WHITE_BRUSH 0
#define IDC_ARROW ((LPCSTR)32512)
#define WS_OVERLAPPED 0
#define WS_CAPTION 0x00C00000UL
#define WS_VISIBLE 0x10000000UL
#define PM_REMOVE 1
#define WM_DESTROY 2

int BitBlt(HDC, int, int, int, int, HDC, int, int, DWORD);
BOOL PatBlt(HDC, int, int, int, int, DWORD);
int SetDIBitsToDevice(HDC, int, int, DWORD, DWORD, int, int, UINT, UINT, const void *, const BITMAPINFO *, UINT);
int StretchDIBits(HDC, int, int, int, int, int, int, int, int, const void *, const BITMAPINFO *, UINT, DWORD);
HBITMAP CreateCompatibleBitmap(HDC, int, int);
HBITMAP CreateDIBSection(HDC, const BITMAPINFO *, UINT, void **, HANDLE, DWORD);
HDC CreateCompatibleDC(HDC);
HGDIOBJ SelectObject(HDC, HGDIOBJ);
BOOL DeleteObject(HGDIOBJ);
BOOL DeleteDC(HDC);
HBRUSH CreateSolidBrush(COLORREF);
HGDIOBJ GetStockObject(int);
LONG GetBitmapBits(HBITMAP, LONG, void *);
COLORREF SetPixel(HDC, int, int, COLORREF);
COLORREF GetNearestColor(HDC, COLORREF);
HPALETTE CreateHalftonePalette(HDC);
UINT GetPaletteEntries(HPALETTE, UINT, UINT, PALETTEENTRY *);
HPALETTE SelectPalette(HDC, HPALETTE, BOOL);
UINT RealizePalette(HDC);
UINT GetSystemPaletteEntries(HDC, UINT, UINT, PALETTEENTRY *);
HPALETTE CreatePalette(const LOGPALETTE *);
UINT GetNearestPaletteIndex(HPALETTE, COLORREF);
BOOL SetForegroundWindow(HWND);
HWND GetForegroundWindow(void);
int GetDeviceCaps(HDC, int);
HDC GetDC(HWND);
int ReleaseDC(HWND, HDC);
int GetSystemMetrics(int);
int RegisterClassA(const WNDCLASSA *);
HWND CreateWindowExA(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, void *, HINSTANCE, void *);
BOOL ShowWindow(HWND, int);
BOOL UpdateWindow(HWND);
BOOL DestroyWindow(HWND);
LRESULT DefWindowProcA(HWND, UINT, WPARAM, LPARAM);
void PostQuitMessage(int);
HCURSOR LoadCursorA(HINSTANCE, LPCSTR);
BOOL PeekMessageA(MSG *, HWND, UINT, UINT, UINT);
BOOL TranslateMessage(const MSG *);
LRESULT DispatchMessageA(const MSG *);
BOOL QueryPerformanceFrequency(LARGE_INTEGER *);
BOOL QueryPerformanceCounter(LARGE_INTEGER *);
DWORD GetTickCount(void);
BOOL GetVersionExA(OSVERSIONINFOA *);
void GlobalMemoryStatus(MEMORYSTATUS *);
HMODULE GetModuleHandleA(LPCSTR);
FARPROC GetProcAddress(HMODULE, LPCSTR);
HANDLE CreateFileA(LPCSTR, DWORD, DWORD, void *, DWORD, DWORD, HANDLE);
DWORD GetFileSize(HANDLE, DWORD *);
BOOL ReadFile(HANDLE, void *, DWORD, DWORD *, void *);
BOOL WriteFile(HANDLE, const void *, DWORD, DWORD *, void *);
BOOL CloseHandle(HANDLE);
HANDLE GetProcessHeap(void);
void *HeapAlloc(HANDLE, DWORD, size_t);
BOOL HeapFree(HANDLE, DWORD, void *);
int wvsprintfA(char *, const char *, va_list);
int wsprintfA(char *, const char *, ...);
#endif
