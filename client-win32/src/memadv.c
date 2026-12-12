/* Splitweb Win32 client: Windows 9x platform memory advisor (D5.2;
 * docs/d/D5-WIN9X-MEMORY.md §13.2). */
#include <string.h>
#include "sw_win.h"
#include "memadv.h"

#ifndef HKEY_DYN_DATA
#define HKEY_DYN_DATA ((HKEY)0x80000006UL)
#endif

static const char *const req_names[6] = {
    "VMM\\cpgFree",
    "VMM\\cpgDiskcache",
    "VMM\\cpgDiskcacheMin",
    "VMM\\cpgSwapfileInUse",
    "VMM\\cPageOuts",
    "VMM\\cpgSwapfile"
};

static const char *const opt_names[2] = {
    "VCACHE\\cCurPages",
    "VCACHE\\cMinPages"
};

static sw_u32 diff_u32(sw_u32 a, sw_u32 b)
{
    return a >= b ? a - b : b - a;
}

static int query_dw(const mem_advisor *a, HKEY k, const char *name, DWORD *out)
{
    DWORD type = 0, len = sizeof(DWORD), v = 0;
    if (a->reg_query(k, name, NULL, &type, (LPBYTE)&v, &len) != ERROR_SUCCESS)
        return 0;
    if (len != sizeof(DWORD))
        return 0;
    if (out)
        *out = v;
    return 1;
}

void memadv_open(mem_advisor *a)
{
    HKEY sk = NULL;
    int i, ok_req = 0;
    memset(a, 0, sizeof(*a));
    a->advapi = LoadLibraryA("ADVAPI32.DLL");
    if (!a->advapi)
        return;
    a->reg_open = (ma_reg_open_fn)GetProcAddress(a->advapi, "RegOpenKeyExA");
    a->reg_query = (ma_reg_query_fn)GetProcAddress(a->advapi, "RegQueryValueExA");
    a->reg_close = (ma_reg_close_fn)GetProcAddress(a->advapi, "RegCloseKey");
    if (!a->reg_open || !a->reg_query || !a->reg_close) {
        FreeLibrary(a->advapi);
        memset(a, 0, sizeof(*a));
        return;
    }
    if (a->reg_open(HKEY_DYN_DATA, "PerfStats\\StartStat", 0, KEY_READ, &sk) != ERROR_SUCCESS)
        return;
    for (i = 0; i < 6; i++) {
        if (query_dw(a, sk, req_names[i], NULL))
            ok_req++;
    }
    a->has_vcur = query_dw(a, sk, opt_names[0], NULL);
    a->has_vmin = query_dw(a, sk, opt_names[1], NULL);
    a->reg_close(sk);
    a->started = 1;           /* StopStat is owed from here on, even if unusable */
    if (ok_req < 5)
        return;
    if (a->reg_open(HKEY_DYN_DATA, "PerfStats\\StatData", 0, KEY_READ, &a->stat_key) != ERROR_SUCCESS) {
        a->stat_key = NULL;
        return;
    }
    a->perf_open = 1;
}

void memadv_close(mem_advisor *a)
{
    if (!a)
        return;
    if (a->stat_key && a->reg_close) {
        a->reg_close(a->stat_key);
        a->stat_key = NULL;
    }
    if (a->started && a->reg_open && a->reg_query && a->reg_close) {
        HKEY sk = NULL;
        int i;
        if (a->reg_open(HKEY_DYN_DATA, "PerfStats\\StopStat", 0, KEY_READ, &sk) == ERROR_SUCCESS) {
            for (i = 0; i < 6; i++)
                query_dw(a, sk, req_names[i], NULL);
            if (a->has_vcur)
                query_dw(a, sk, opt_names[0], NULL);
            if (a->has_vmin)
                query_dw(a, sk, opt_names[1], NULL);
            a->reg_close(sk);
        }
    }
    a->perf_open = 0;
    a->started = 0;
    if (a->advapi) {
        FreeLibrary(a->advapi);
        a->advapi = NULL;
    }
    a->reg_open = 0;
    a->reg_query = 0;
    a->reg_close = 0;
}

void memadv_sample(mem_advisor *a, mc_snapshot *sn)
{
    MEMORYSTATUS ms;
    LONGLONG t0;
    unsigned long us;
    DWORD v[6], vcur = 0, vmin = 0;
    int ok[6], ok_vcur = 0, ok_vmin = 0;
    int i, cache_ok, paging_ok;

    memset(sn, 0, sizeof(*sn));
    t0 = clock_now();
    ms.dwLength = sizeof(ms);
    GlobalMemoryStatus(&ms);
    sn->phys_total = (sw_u32)ms.dwTotalPhys;
    sn->phys_free = (sw_u32)ms.dwAvailPhys;

    if (!a || !a->perf_open || !a->stat_key || a->forced_off) {
        /* Clean fallback on NT or Win95 without PerfStats: not a read error.
           forced_off: the test-script switch that simulates this case. */
        goto done;
    }

    for (i = 0; i < 6; i++) {
        v[i] = 0;
        ok[i] = query_dw(a, a->stat_key, req_names[i], &v[i]);
    }
    if (a->has_vcur)
        ok_vcur = query_dw(a, a->stat_key, opt_names[0], &vcur);
    if (a->has_vmin)
        ok_vmin = query_dw(a, a->stat_key, opt_names[1], &vmin);

    /* Validate cache counters: cpgFree (v[0]), cpgDiskcache (v[1]), cpgDiskcacheMin (v[2]) */
    cache_ok = ok[0] && ok[1] && ok[2] && sn->phys_total > 0;
    if (cache_ok) {
        if ((sw_u32)v[0] > sn->phys_total
            || diff_u32((sw_u32)v[0], sn->phys_free) > 256UL * MC_KIB)
            cache_ok = 0;
        else if ((sw_u32)v[1] > sn->phys_total || (sw_u32)v[1] < (sw_u32)v[2])
            cache_ok = 0;
        if (cache_ok && ok_vcur) {
            if ((sw_u32)vcur > sn->phys_total / 4096UL
                || diff_u32((sw_u32)vcur * 4096UL, (sw_u32)v[1]) > 64UL * MC_KIB)
                cache_ok = 0;
        }
        if (cache_ok && ok_vmin) {
            if ((sw_u32)vmin > sn->phys_total / 4096UL
                || diff_u32((sw_u32)vmin * 4096UL, (sw_u32)v[2]) > 64UL * MC_KIB)
                cache_ok = 0;
        }
    }
    if (cache_ok) {
        sn->phys_free = (sw_u32)v[0];
        sn->cache_current = (sw_u32)v[1];
        sn->cache_min = (sw_u32)v[2];
        sn->cache_reliable = 1;
    }

    /* Validate paging counters: cpgSwapfileInUse (v[3]), cPageOuts (v[4]), cpgSwapfile (v[5]) */
    paging_ok = ok[3] && ok[4];
    if (paging_ok) {
        if ((sw_u32)v[3] > 0x80000000UL)
            paging_ok = 0;
        if (paging_ok && ok[5] && v[5] > 0) {
            if (((sw_u32)v[5] & 4095UL) != 0 || (sw_u32)v[3] > (sw_u32)v[5])
                paging_ok = 0;
        }
    }
    if (paging_ok) {
        sn->swap_in_use = (sw_u32)v[3];
        sn->page_outs = (sw_u32)v[4];
        sn->swap_size = ok[5] ? (sw_u32)v[5] : 0UL;
        sn->paging_reliable = 1;
    }

    if (!ok[0] && !ok[1] && !ok[3] && !ok[4])
        sn->read_failed = 1;

done:
    us = clock_us(t0);
    if (a) {
        a->queries++;
        a->total_us += (sw_u32)us;
        if ((sw_u32)us > a->max_us)
            a->max_us = (sw_u32)us;
    }
}
