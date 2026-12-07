/* SYSINFO.EXE: what a benchmark machine is (study 3.4a.2). Read-only: writes only
 * SYSINFO.LOG in its working directory.
 *
 * Reports the processor (GetSystemInfo, and the registry's CentralProcessor key where
 * the system has one; ADVAPI32 is loaded at run time), memory, Windows version, the
 * display (resolution, bits per pixel, raster capabilities) and the timers: the
 * QueryPerformanceCounter frequency, the smallest step it shows and the cost of one
 * call, and the step of GetTickCount. Win32 functions of the original Windows 95. */
#include <windows.h>
#include <stdio.h>

typedef LONG (WINAPI *open_fn)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY);
typedef LONG (WINAPI *query_fn)(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
typedef LONG (WINAPI *close_fn)(HKEY);

static void reg_cpu(FILE *f)
{
    static const char *const names[] = {"VendorIdentifier", "Identifier", "ProcessorNameString", "~MHz"};
    HMODULE adv = LoadLibraryA("ADVAPI32.DLL");
    open_fn ro;
    query_fn rq;
    close_fn rc;
    HKEY k;
    int i;
    if (!adv) {
        fprintf(f, "registry: ADVAPI32 not loaded\n");
        return;
    }
    ro = (open_fn)GetProcAddress(adv, "RegOpenKeyExA");
    rq = (query_fn)GetProcAddress(adv, "RegQueryValueExA");
    rc = (close_fn)GetProcAddress(adv, "RegCloseKey");
    if (!ro || !rq || !rc || ro(HKEY_LOCAL_MACHINE, "HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                                0, KEY_READ, &k) != ERROR_SUCCESS) {
        fprintf(f, "registry: no CentralProcessor key\n");
        FreeLibrary(adv);
        return;
    }
    for (i = 0; i < 4; i++) {
        unsigned char buf[128];
        DWORD type = 0, n = sizeof buf - 1;
        if (rq(k, names[i], NULL, &type, buf, &n) == ERROR_SUCCESS) {
            if (type == REG_DWORD && n == 4)
                fprintf(f, "registry %s: %lu\n", names[i], *(DWORD *)buf);
            else {
                buf[n < sizeof buf ? n : sizeof buf - 1] = 0;
                fprintf(f, "registry %s: %s\n", names[i], (char *)buf);
            }
        }
    }
    rc(k);
    FreeLibrary(adv);
}

static void timers(FILE *f)
{
    LARGE_INTEGER fr, a, b;
    DWORD t0, t1, steps[5];
    double smallest = 1e30, us;
    int i, n;
    if (!QueryPerformanceFrequency(&fr) || fr.QuadPart == 0) {
        fprintf(f, "QueryPerformanceCounter: not available\n");
    } else {
        for (i = 0; i < 200; i++) {
            QueryPerformanceCounter(&a);
            do QueryPerformanceCounter(&b); while (b.QuadPart == a.QuadPart);
            if ((double)(b.QuadPart - a.QuadPart) < smallest)
                smallest = (double)(b.QuadPart - a.QuadPart);
        }
        QueryPerformanceCounter(&a);
        for (i = 0; i < 10000; i++)
            QueryPerformanceCounter(&b);
        us = (double)(b.QuadPart - a.QuadPart) * 1e6 / (double)fr.QuadPart / 10000.0;
        fprintf(f, "QueryPerformanceCounter: frequency %lu Hz, smallest step %.0f ticks = %.3f us,"
                " one call %.3f us\n", (unsigned long)fr.QuadPart, smallest,
                smallest * 1e6 / (double)fr.QuadPart, us);
    }
    for (n = 0; n < 5; n++) {
        t0 = GetTickCount();
        do t1 = GetTickCount(); while (t1 == t0);
        t0 = t1;
        do t1 = GetTickCount(); while (t1 == t0);
        steps[n] = t1 - t0;
    }
    fprintf(f, "GetTickCount steps (ms): %lu %lu %lu %lu %lu\n", steps[0], steps[1], steps[2], steps[3], steps[4]);
}

int main(void)
{
    FILE *f = fopen("SYSINFO.LOG", "w");
    SYSTEM_INFO si;
    MEMORYSTATUS ms;
    OSVERSIONINFOA ov;
    HDC dc;
    if (!f)
        return 1;
    GetSystemInfo(&si);
    fprintf(f, "processor: type %lu, level %u, revision 0x%04x, count %lu\n", si.dwProcessorType,
            (unsigned)si.wProcessorLevel, (unsigned)si.wProcessorRevision, si.dwNumberOfProcessors);
    reg_cpu(f);
    ms.dwLength = sizeof ms;
    GlobalMemoryStatus(&ms);
    fprintf(f, "memory: physical %lu KB, available %lu KB, load %lu%%\n", ms.dwTotalPhys / 1024,
            ms.dwAvailPhys / 1024, ms.dwMemoryLoad);
    ov.dwOSVersionInfoSize = sizeof ov;
    if (GetVersionExA(&ov))
        fprintf(f, "windows: %lu.%lu build %lu platform %lu \"%s\"\n", ov.dwMajorVersion, ov.dwMinorVersion,
                ov.dwBuildNumber & 0xFFFF, ov.dwPlatformId, ov.szCSDVersion);
    dc = GetDC(NULL);
    fprintf(f, "display: %dx%d, %d bits per pixel (%d planes), %d colours reported, raster caps 0x%x,"
            " palette %s\n", GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN),
            GetDeviceCaps(dc, BITSPIXEL), GetDeviceCaps(dc, PLANES), GetDeviceCaps(dc, NUMCOLORS),
            GetDeviceCaps(dc, RASTERCAPS), (GetDeviceCaps(dc, RASTERCAPS) & RC_PALETTE) ? "yes" : "no");
    ReleaseDC(NULL, dc);
    timers(f);
    fclose(f);
    return 0;
}
