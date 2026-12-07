/* Host mock of the Win32 subset src/pal.c uses (D-108): a model of an 8-bit
 * palette display, enough to run the module's realization, verification and
 * fallback logic on the build machine. Not Windows: see palmock.c for what is
 * modelled. */
#ifndef PALMOCK_WINDOWS_H
#define PALMOCK_WINDOWS_H
#include <stddef.h>

#define WINAPI
#define CALLBACK
#define FALSE 0
#define TRUE 1

typedef unsigned long DWORD;
typedef long LONG;
typedef unsigned short WORD;
typedef unsigned char BYTE;
typedef int BOOL;
typedef unsigned int UINT;
typedef DWORD COLORREF;
typedef const char *LPCSTR;
typedef struct mock_win *HWND;
typedef void *HINSTANCE, *HMODULE, *HMENU;
typedef struct mock_obj *HGDIOBJ, *HBITMAP, *HPALETTE;
typedef struct mock_dc *HDC;
typedef long LRESULT;
typedef unsigned long WPARAM;
typedef long LPARAM;
typedef void (*FARPROC)(void);   /* generic, as GCC expects for casts */
typedef LRESULT (*WNDPROC)(HWND, UINT, WPARAM, LPARAM);

typedef struct { long x, y; } POINT;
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
typedef struct { BITMAPINFOHEADER bmiHeader; RGBQUAD bmiColors[1]; } BITMAPINFO;
typedef struct { WORD palVersion, palNumEntries; PALETTEENTRY palPalEntry[1]; } LOGPALETTE;
typedef struct {
    UINT style; WNDPROC lpfnWndProc; int cbClsExtra, cbWndExtra; HINSTANCE hInstance; void *hIcon;
    void *hCursor; void *hbrBackground; LPCSTR lpszMenuName, lpszClassName;
} WNDCLASSA;

#define RGB(r, g, b) ((COLORREF)(((BYTE)(r)) | ((DWORD)(BYTE)(g) << 8) | ((DWORD)(BYTE)(b) << 16)))
#define PALETTEINDEX(i) ((COLORREF)(0x01000000UL | (DWORD)(WORD)(i)))
#define BI_RGB 0
#define DIB_RGB_COLORS 0
#define DIB_PAL_COLORS 1
#define PC_NOCOLLAPSE 4
#define BITSPIXEL 12
#define PLANES 14
#define RASTERCAPS 38
#define SIZEPALETTE 104
#define RC_PALETTE 0x0100
#define SM_CXSCREEN 0
#define SM_CYSCREEN 1
#define DEFAULT_PALETTE 15
#define WS_POPUP 0x80000000UL
#define WS_VISIBLE 0x10000000UL
#define WS_EX_TOPMOST 0x00000008UL
#define WS_EX_TOOLWINDOW 0x00000080UL
#define WM_QUERYNEWPALETTE 0x030F
#define WM_PALETTECHANGED 0x0311

int GetDeviceCaps(HDC, int);
UINT GetSystemPaletteEntries(HDC, UINT, UINT, PALETTEENTRY *);
UINT GetPaletteEntries(HPALETTE, UINT, UINT, PALETTEENTRY *);
HPALETTE CreatePalette(const LOGPALETTE *);
HPALETTE SelectPalette(HDC, HPALETTE, BOOL);
UINT RealizePalette(HDC);
BOOL UnrealizeObject(HGDIOBJ);
HBITMAP CreateCompatibleBitmap(HDC, int, int);
HDC CreateCompatibleDC(HDC);
BOOL DeleteDC(HDC);
HGDIOBJ SelectObject(HDC, HGDIOBJ);
BOOL DeleteObject(HGDIOBJ);
HGDIOBJ GetStockObject(int);
BOOL SetViewportOrgEx(HDC, int, int, POINT *);
int SetDIBitsToDevice(HDC, int, int, DWORD, DWORD, int, int, UINT, UINT, const void *, const BITMAPINFO *, UINT);
LONG GetBitmapBits(HBITMAP, LONG, void *);
HDC GetDC(HWND);
int ReleaseDC(HWND, HDC);
HMODULE GetModuleHandleA(LPCSTR);
FARPROC GetProcAddress(HMODULE, LPCSTR);
int RegisterClassA(const WNDCLASSA *);
HWND CreateWindowExA(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, void *);
BOOL DestroyWindow(HWND);
BOOL SetForegroundWindow(HWND);
HWND GetForegroundWindow(void);
int GetSystemMetrics(int);
LRESULT DefWindowProcA(HWND, UINT, WPARAM, LPARAM);

/* mock controls */
extern int mock_bpp;               /* 8: a 256-colour palette display */
extern int mock_no_halftone;       /* CreateHalftonePalette not exported */
extern long mock_live_dcs;
void mock_reset(void);
const PALETTEENTRY *mock_system_palette(void);
const BYTE *mock_bits(HBITMAP);
#endif
