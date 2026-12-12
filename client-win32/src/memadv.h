/* Splitweb Win32 client: Windows 9x platform memory advisor (D5.2;
 * docs/d/D5-WIN9X-MEMORY.md §13.2).
 *
 * Lives strictly in the Win32 backend (outside libsplitweb). Uses only
 * GlobalMemoryStatus and dynamically resolved ADVAPI32.DLL registry calls
 * (RegOpenKeyExA, RegQueryValueExA, RegCloseKey; all present in Windows 95,
 * KB174631). No background threads, no VirtualQuery walks, no timers.
 * Falls back cleanly to GlobalMemoryStatus().dwAvailPhys whenever PerfStats
 * is absent (e.g. Windows NT) or counters fail consistency checks. */
#ifndef MEMADV_H
#define MEMADV_H

#include <windows.h>
#include "memctrl.h"

typedef LONG (WINAPI *ma_reg_open_fn)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY);
typedef LONG (WINAPI *ma_reg_query_fn)(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
typedef LONG (WINAPI *ma_reg_close_fn)(HKEY);

typedef struct mem_advisor {
    HMODULE advapi;
    ma_reg_open_fn reg_open;
    ma_reg_query_fn reg_query;
    ma_reg_close_fn reg_close;
    HKEY stat_key;            /* open handle to HKEY_DYN_DATA\PerfStats\StatData */
    int started;              /* 1 iff StartStat was opened and queried (StopStat owed) */
    int perf_open;            /* 1 iff StartStat succeeded and stat_key is open */
    int has_vcur, has_vmin;   /* optional VCACHE page cross-checks started */
    int forced_off;           /* test scripts only ("memadv off"): sample as without PerfStats */
    /* Overhead diagnostics (QPC microseconds, populated via clock_now/clock_us) */
    sw_u32 queries;
    sw_u32 total_us;
    sw_u32 max_us;
} mem_advisor;

void memadv_open(mem_advisor *a);
void memadv_close(mem_advisor *a);
void memadv_sample(mem_advisor *a, mc_snapshot *sn);

#endif
