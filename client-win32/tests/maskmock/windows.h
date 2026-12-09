/* Host mock of the Win32 subset src/mask.c uses (D-117): a model of the
 * display formats the client composes masks in, and of the 256-colour palette
 * band's GDI path. Not Windows: see maskmock.c for what is modelled. */
#ifndef MASKMOCK_WINDOWS_H
#define MASKMOCK_WINDOWS_H
#include <stddef.h>

#define WINAPI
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
typedef void *HMODULE, *HANDLE;
typedef struct mock_obj *HGDIOBJ, *HBITMAP, *HBRUSH;
typedef struct mock_dc *HDC;
typedef void (*FARPROC)(void);

typedef struct { long left, top, right, bottom; } RECT;
typedef struct { long x, y; } POINT;
typedef struct { BYTE rgbBlue, rgbGreen, rgbRed, rgbReserved; } RGBQUAD;
typedef struct {
    DWORD biSize;
    LONG biWidth, biHeight;
    WORD biPlanes, biBitCount;
    DWORD biCompression, biSizeImage;
    LONG biXPelsPerMeter, biYPelsPerMeter;
    DWORD biClrUsed, biClrImportant;
} BITMAPINFOHEADER;
typedef struct { BITMAPINFOHEADER bmiHeader; RGBQUAD bmiColors[1]; } BITMAPINFO;

#define RGB(r, g, b) ((COLORREF)(((BYTE)(r)) | ((DWORD)(BYTE)(g) << 8) | ((DWORD)(BYTE)(b) << 16)))
#define PALETTEINDEX(i) ((COLORREF)(0x01000000UL | (DWORD)(WORD)(i)))
#define BI_RGB 0
#define BI_BITFIELDS 3
#define DIB_RGB_COLORS 0
#define BITSPIXEL 12
#define PLANES 14
#define RASTERCAPS 38
#define RC_PALETTE 0x0100
#define ETO_OPAQUE 2

int GetDeviceCaps(HDC, int);
HBITMAP CreateCompatibleBitmap(HDC, int, int);
HBITMAP CreateDIBSection(HDC, const BITMAPINFO *, UINT, void **, HANDLE, DWORD);
HDC CreateCompatibleDC(HDC);
BOOL DeleteDC(HDC);
HGDIOBJ SelectObject(HDC, HGDIOBJ);
BOOL DeleteObject(HGDIOBJ);
COLORREF SetPixel(HDC, int, int, COLORREF);
LONG GetBitmapBits(HBITMAP, LONG, void *);
COLORREF SetBkColor(HDC, COLORREF);
BOOL ExtTextOutA(HDC, int, int, UINT, const RECT *, LPCSTR, UINT, const int *);
HBRUSH CreateSolidBrush(COLORREF);
int StretchDIBits(HDC, int, int, int, int, int, int, int, int, const void *, const BITMAPINFO *, UINT, DWORD);
BOOL SetViewportOrgEx(HDC, int, int, POINT *);
HMODULE GetModuleHandleA(LPCSTR);
FARPROC GetProcAddress(HMODULE, LPCSTR);

/* mock controls */
#define MOCK_555 1
#define MOCK_565 2
#define MOCK_24 3
#define MOCK_32 4
#define MOCK_PAL8 5
#define MOCK_16_OTHER 6     /* a 16-bit display with other channel masks */
#define MOCK_4 7            /* 16 colours */
extern int mock_display;
extern int mock_no_dib;     /* CreateDIBSection fails */
extern int mock_no_flush;   /* GdiFlush not exported */
extern int mock_driver_round, mock_dib_round;   /* fills round to the nearest level */
extern int mock_dib_left;   /* CreateDIBSection succeeds this many more times; -1: always */
extern long mock_live_objs, mock_live_dcs, mock_flushes, mock_brushes_made, mock_rop_calls;
void mock_reset(int display);
/* raw pixels of a bitmap (DIB section bits or compatible bitmap storage) */
BYTE *mock_pixels(HBITMAP b, long *stride, int *bottom_up);
#endif
