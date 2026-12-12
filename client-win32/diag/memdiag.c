/* memdiag: Windows 9x memory-availability diagnostic (D5 memory investigation,
 * docs/d/D5-WIN9X-MEMORY.md).
 *
 *   MEMDIAG OUT.TXT [CHILD COMMAND LINE...]
 *   MEMDIAG --idle            (the minimal control process: does nothing, exits)
 *
 * Records, without creating memory pressure (no allocation beyond small static
 * buffers, no file I/O until the single write at exit):
 *  - system uptime (GetTickCount) and every GlobalMemoryStatus field;
 *  - the System Monitor counters of the VMM and VCACHE objects, read through the
 *    HKEY_DYN_DATA\PerfStats registry interface (StartStat / StatData / StopStat). The
 *    protocol is KB174631's (StartStat, StatData, StopStat; DWORD values). The
 *    counter names are not assumed: they are enumerated from
 *    HKLM\System\CurrentControlSet\Control\PerfStats\Enum on the machine, with their
 *    display names. Absent interface (Windows NT): reported, not an error;
 *  - this process's committed private pages (VirtualQuery).
 * Sequence: start, a 2 s idle baseline, two runs of the minimal control process (self
 * with --idle), then the child command line if given (sampled every 500 ms while it
 * runs), then samples 0, 1, 3 and 10 s after it ends.
 * Win95 APIs only; C89; OpenWatcom (wcc386 -bt=nt -4r -fpc). */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <windows.h>

#ifndef HKEY_DYN_DATA
#define HKEY_DYN_DATA ((HKEY)0x80000006UL)
#endif

#define MAXC 48                 /* counters read */
#define OUTSZ 28000             /* below the 32 KiB diagnostic output limit */

static char out[OUTSZ];
static size_t outlen;
static int truncated;
static char cname[MAXC][64];    /* "VMM\cpgFree" */
static int ncounter;
static int perf_ok;
static DWORD t0;

static void o(const char *fmt, ...)
{
    va_list ap;
    char line[512];
    int n;
    va_start(ap, fmt);
    n = _vsnprintf(line, sizeof(line) - 1, fmt, ap);
    va_end(ap);
    if (n < 0)
        n = (int)sizeof(line) - 1;
    line[n] = 0;
    if (outlen + (size_t)n + 32 >= OUTSZ) {
        truncated = 1;
        return;
    }
    memcpy(out + outlen, line, (size_t)n);
    outlen += (size_t)n;
}

static int want_object(const char *obj)
{
    return !lstrcmpiA(obj, "VMM") || !lstrcmpiA(obj, "VCACHE");
}

/* Enumerates the registered counters; keeps those of VMM and VCACHE. */
static void enumerate(void)
{
    HKEY e, ok, ck;
    char obj[64], ctr[64], disp[128], diff[16];
    DWORD i, j, len, type;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "System\\CurrentControlSet\\Control\\PerfStats\\Enum", 0,
                      KEY_READ, &e) != ERROR_SUCCESS) {
        o("perfstats: no Enum key (interface absent)\n");
        return;
    }
    o("perfstats objects:");
    for (i = 0; RegEnumKeyA(e, i, obj, sizeof(obj)) == ERROR_SUCCESS; i++)
        o(" %s", obj);
    o("\n");
    for (i = 0; RegEnumKeyA(e, i, obj, sizeof(obj)) == ERROR_SUCCESS; i++) {
        if (!want_object(obj) || RegOpenKeyExA(e, obj, 0, KEY_READ, &ok) != ERROR_SUCCESS)
            continue;
        for (j = 0; RegEnumKeyA(ok, j, ctr, sizeof(ctr)) == ERROR_SUCCESS; j++) {
            disp[0] = 0;
            strcpy(diff, "?");
            if (RegOpenKeyExA(ok, ctr, 0, KEY_READ, &ck) == ERROR_SUCCESS) {
                len = sizeof(disp) - 1;
                if (RegQueryValueExA(ck, "Name", NULL, &type, (LPBYTE)disp, &len) != ERROR_SUCCESS)
                    disp[0] = 0;
                disp[sizeof(disp) - 1] = 0;
                len = sizeof(diff) - 1;
                if (RegQueryValueExA(ck, "Differentiate", NULL, &type, (LPBYTE)diff, &len) != ERROR_SUCCESS)
                    strcpy(diff, "?");
                else if (type != REG_SZ)
                    sprintf(diff, "type%lu:%02x", (unsigned long)type, (unsigned)(unsigned char)diff[0]);
                diff[sizeof(diff) - 1] = 0;
                RegCloseKey(ck);
            }
            if (ncounter < MAXC && strlen(obj) + strlen(ctr) + 2 <= sizeof(cname[0])) {
                sprintf(cname[ncounter], "%s\\%s", obj, ctr);
                o("counter c%d %s \"%s\" differentiate %s\n", ncounter, cname[ncounter], disp, diff);
                ncounter++;
            }
        }
        RegCloseKey(ok);
    }
    RegCloseKey(e);
}

/* Reads (or starts, or stops) every kept counter through one PerfStats key. */
static int perf_query(const char *key, DWORD *val)
{
    HKEY k;
    int c, ok = 0;
    DWORD type, len, v;
    if (RegOpenKeyExA(HKEY_DYN_DATA, key, 0, KEY_READ, &k) != ERROR_SUCCESS)
        return 0;
    for (c = 0; c < ncounter; c++) {
        v = 0xFFFFFFFFUL;
        len = sizeof(v);
        if (RegQueryValueExA(k, cname[c], NULL, &type, (LPBYTE)&v, &len) == ERROR_SUCCESS)
            ok++;
        if (val)
            val[c] = v;
    }
    RegCloseKey(k);
    return ok;
}

static unsigned long private_kib(void)
{
    MEMORY_BASIC_INFORMATION mb;
    const char *p = (const char *)0x10000;
    unsigned long priv = 0;
    while ((unsigned long)p < 0x7FFF0000UL && VirtualQuery(p, &mb, sizeof(mb)) == sizeof(mb)) {
        if (mb.RegionSize == 0)
            break;
        if (mb.State == MEM_COMMIT && mb.Type == MEM_PRIVATE)
            priv += (unsigned long)mb.RegionSize;
        p = (const char *)mb.BaseAddress + mb.RegionSize;
    }
    return priv / 1024;
}

/* One sample line: label, ms since start, uptime s, GlobalMemoryStatus in KiB, counters. */
static void sample(const char *label)
{
    MEMORYSTATUS ms;
    DWORD v[MAXC];
    DWORD now = GetTickCount();
    int c;
    ms.dwLength = sizeof(ms);
    GlobalMemoryStatus(&ms);
    o("S %-10s t=%lu up=%lu load=%lu availphys=%lu availpf=%lu totalpf=%lu availvirt=%lu priv=%lu",
      label, (unsigned long)(now - t0), (unsigned long)(now / 1000UL), (unsigned long)ms.dwMemoryLoad,
      (unsigned long)(ms.dwAvailPhys / 1024), (unsigned long)(ms.dwAvailPageFile / 1024),
      (unsigned long)(ms.dwTotalPageFile / 1024), (unsigned long)(ms.dwAvailVirtual / 1024),
      private_kib());
    if (perf_ok && perf_query("PerfStats\\StatData", v))
        for (c = 0; c < ncounter; c++)
            o(" c%d=%lu", c, (unsigned long)v[c]);
    o("\n");
}

static int run_child(const char *cmd, const char *label, int sample_while)
{
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    char buf[512];
    DWORD rc = 0xFFFFFFFFUL, w, start;
    int n = 0;
    if (strlen(cmd) >= sizeof(buf))
        return 0;
    strcpy(buf, cmd);
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    memset(&pi, 0, sizeof(pi));
    start = GetTickCount();
    if (!CreateProcessA(NULL, buf, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        o("child %s: CreateProcessA failed, error %lu\n", label, (unsigned long)GetLastError());
        return 0;
    }
    for (;;) {
        w = WaitForSingleObject(pi.hProcess, sample_while ? 500 : 120000UL);
        if (w != WAIT_TIMEOUT)
            break;
        if (n < 200) {
            sample("running");
            n++;
        }
    }
    GetExitCodeProcess(pi.hProcess, &rc);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    o("child %s: exit %lu after %lu ms\n", label, (unsigned long)rc, (unsigned long)(GetTickCount() - start));
    return 1;
}

int main(int argc, char **argv)
{
    char self[260], cmd[512];
    OSVERSIONINFOA v;
    HANDLE f;
    DWORD wr;
    int i;
    if (argc == 2 && !strcmp(argv[1], "--idle"))
        return 0;
    if (argc < 2) {
        fprintf(stderr, "usage: memdiag OUT.TXT [CHILD COMMAND LINE...]\n");
        return 2;
    }
    t0 = GetTickCount();
    v.dwOSVersionInfoSize = sizeof(v);
    GetVersionExA(&v);
    o("# Splitweb memdiag 1\n");
    o("windows %lu.%lu build %lu platform %lu; uptime %lu s\n", (unsigned long)v.dwMajorVersion,
      (unsigned long)v.dwMinorVersion, (unsigned long)(v.dwBuildNumber & 0xFFFF),
      (unsigned long)v.dwPlatformId, (unsigned long)(t0 / 1000UL));
    {
        MEMORYSTATUS ms;
        ms.dwLength = sizeof(ms);
        GlobalMemoryStatus(&ms);
        o("total physical %lu KiB, total virtual %lu KiB\n", (unsigned long)(ms.dwTotalPhys / 1024),
          (unsigned long)(ms.dwTotalVirtual / 1024));
    }
    o("units: KiB except counters (raw PerfStats DWORD values)\n");
    enumerate();
    if (ncounter) {
        perf_ok = perf_query("PerfStats\\StartStat", NULL) > 0;
        o("perfstats: %d counters, start %s\n", ncounter, perf_ok ? "ok" : "failed");
    }
    sample("start");
    for (i = 0; i < 4; i++) {
        Sleep(500);
        sample("idle");
    }
    if (!GetModuleFileNameA(NULL, self, sizeof(self)) || strlen(self) + 8 >= sizeof(cmd))
        strcpy(self, "MEMDIAG.EXE");
    sprintf(cmd, "\"%s\" --idle", self);
    for (i = 0; i < 2; i++) {
        run_child(cmd, "control", 0);
        sample("ctl-exit");
        Sleep(1000);
        sample("ctl+1s");
    }
    if (argc > 2) {
        cmd[0] = 0;
        for (i = 2; i < argc; i++) {
            if (strlen(cmd) + strlen(argv[i]) + 2 >= sizeof(cmd))
                break;
            if (i > 2)
                strcat(cmd, " ");
            strcat(cmd, argv[i]);
        }
        sample("pre-child");
        run_child(cmd, "main", 1);
        sample("exit+0s");
        Sleep(1000);
        sample("exit+1s");
        Sleep(2000);
        sample("exit+3s");
        Sleep(7000);
        sample("exit+10s");
    }
    if (perf_ok)
        perf_query("PerfStats\\StopStat", NULL);
    if (truncated)
        o("output truncated\n");
    f = CreateFileA(argv[1], GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return 3;
    WriteFile(f, out, (DWORD)outlen, &wr, NULL);
    CloseHandle(f);
    return 0;
}
