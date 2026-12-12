/* memdiag: Windows 9x memory-availability diagnostic (D5 memory investigation,
 * docs/d/D5-WIN9X-MEMORY.md).
 *
 *   MEMDIAG OUT.TXT [CHILD COMMAND LINE...]
 *   MEMDIAG OUT.TXT --touch   (D5.1 bounded VCache reclamation experiment, §10)
 *   MEMDIAG --idle            (the minimal control process: does nothing, exits)
 *
 * Default mode records, without creating memory pressure (no allocation beyond
 * small static buffers, no file I/O until the single write at exit):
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
 *
 * --touch mode (D5-WIN9X-MEMORY.md §10): single process, validates required Win9x
 * cache and paging counters before touching memory, allocates and touches 512 KiB
 * blocks up to min(16 MiB, free + min(8 MiB, R/4)) with immediate stop on paging,
 * >250 ms step latency, allocation failure or 20 s grow limit, then holds, performs
 * adaptive partial release, full release, and responsiveness / 1 MiB re-touch checks.
 *
 * Win95 APIs only; C89; OpenWatcom (wcc386 -bt=nt -4r -fpc). */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <windows.h>

#ifndef HKEY_DYN_DATA
#define HKEY_DYN_DATA ((HKEY)0x80000006UL)
#endif

#define MAXC 48                 /* counters read */
#define OUTSZ 30000             /* below the 32 KiB diagnostic output limit */
#define TOUCH_STEP (512UL * 1024UL)
#define TOUCH_MAX_BYTES (16UL * 1024UL * 1024UL)
#define TOUCH_MAX_BLOCKS 32
#define TOUCH_MIN_RECLAIM (8UL * 1024UL * 1024UL)
#define TOUCH_OVER_FREE_CAP (8UL * 1024UL * 1024UL)
#define TOUCH_STOP_PAGEOUTS 64UL
#define TOUCH_STOP_SWAP_BYTES (256UL * 1024UL)
#define TOUCH_STOP_STEP_US 250000UL
#define TOUCH_STOP_GROW_MS 20000UL

static char out[OUTSZ];
static size_t outlen;
static int truncated;
static char cname[MAXC][64];    /* "VMM\cpgFree" */
static int ncounter;
static int perf_ok;
static DWORD t0;
static LONGLONG qpf_hz;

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
static int perf_query_ex(const char *key, DWORD *val, unsigned char *valid)
{
    HKEY k;
    int c, ok = 0;
    DWORD type, len, v;
    if (valid)
        memset(valid, 0, (size_t)ncounter);
    if (RegOpenKeyExA(HKEY_DYN_DATA, key, 0, KEY_READ, &k) != ERROR_SUCCESS)
        return 0;
    for (c = 0; c < ncounter; c++) {
        v = 0xFFFFFFFFUL;
        len = sizeof(v);
        if (RegQueryValueExA(k, cname[c], NULL, &type, (LPBYTE)&v, &len) == ERROR_SUCCESS &&
            len == sizeof(DWORD)) {
            ok++;
            if (valid)
                valid[c] = 1;
        }
        if (val)
            val[c] = v;
    }
    RegCloseKey(k);
    return ok;
}

static int perf_query(const char *key, DWORD *val)
{
    return perf_query_ex(key, val, NULL);
}

static int find_counter(const char *name)
{
    int c;
    for (c = 0; c < ncounter; c++) {
        if (!lstrcmpiA(cname[c], name))
            return c;
    }
    return -1;
}

static unsigned long qpc_us(LONGLONG a, LONGLONG b)
{
    LONGLONG dt, sec, rem;
    if (qpf_hz <= 0 || b <= a)
        return 0;
    dt = b - a;
    sec = dt / qpf_hz;
    rem = dt % qpf_hz;
    return (unsigned long)(sec * 1000000 + (rem * 1000000) / qpf_hz);
}

static unsigned long diff_ul(unsigned long a, unsigned long b)
{
    return a >= b ? a - b : b - a;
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
static int sample_cap(const char *label, MEMORYSTATUS *ms_out, DWORD *v_out, unsigned char *valid_out)
{
    MEMORYSTATUS ms;
    DWORD v[MAXC];
    unsigned char valid[MAXC];
    DWORD now = GetTickCount();
    int c, got = 0;
    ms.dwLength = sizeof(ms);
    GlobalMemoryStatus(&ms);
    memset(valid, 0, sizeof(valid));
    if (perf_ok)
        got = perf_query_ex("PerfStats\\StatData", v, valid);
    o("S %-10s t=%lu up=%lu load=%lu availphys=%lu availpf=%lu totalpf=%lu availvirt=%lu priv=%lu",
      label, (unsigned long)(now - t0), (unsigned long)(now / 1000UL), (unsigned long)ms.dwMemoryLoad,
      (unsigned long)(ms.dwAvailPhys / 1024), (unsigned long)(ms.dwAvailPageFile / 1024),
      (unsigned long)(ms.dwTotalPageFile / 1024), (unsigned long)(ms.dwAvailVirtual / 1024),
      private_kib());
    if (got) {
        for (c = 0; c < ncounter; c++)
            o(" c%d=%lu", c, (unsigned long)v[c]);
    }
    o("\n");
    if (ms_out)
        *ms_out = ms;
    if (v_out)
        memcpy(v_out, v, sizeof(v));
    if (valid_out)
        memcpy(valid_out, valid, sizeof(valid));
    return got;
}

static void sample(const char *label)
{
    sample_cap(label, NULL, NULL, NULL);
}

typedef struct {
    int free_i, cache_i, cmin_i, commit_i, po_i, swuse_i;
    int swsize_i, pi_i, disc_i, vcur_i, vmin_i, vlru_i, vrand_i, vfail_i;
} touch_idx;

typedef struct {
    MEMORYSTATUS ms;
    DWORD v[MAXC];
    unsigned char valid[MAXC];
    int req_ok;
} touch_snap;

static void snap_read(const touch_idx *ix, touch_snap *sn)
{
    sn->ms.dwLength = sizeof(sn->ms);
    GlobalMemoryStatus(&sn->ms);
    memset(sn->valid, 0, sizeof(sn->valid));
    sn->req_ok = 0;
    if (!perf_ok || !perf_query_ex("PerfStats\\StatData", sn->v, sn->valid))
        return;
    if (sn->valid[ix->free_i] && sn->valid[ix->cache_i] && sn->valid[ix->cmin_i] &&
        sn->valid[ix->commit_i] && sn->valid[ix->po_i] && sn->valid[ix->swuse_i])
        sn->req_ok = 1;
}

static void o_opt_counter(const char *tag, int idx, const touch_snap *sn)
{
    if (idx >= 0 && sn->valid[idx])
        o(" %s=%lu", tag, (unsigned long)sn->v[idx]);
    else
        o(" %s=na", tag);
}

static void sample_t(const char *label, int step, unsigned long kib, unsigned long step_us,
                     const touch_idx *ix, touch_snap *sn)
{
    DWORD now = GetTickCount();
    snap_read(ix, sn);
    o("T %-8s step=%d kib=%lu us=%lu t=%lu load=%lu ap=%lu priv=%lu",
      label, step, kib, step_us, (unsigned long)(now - t0),
      (unsigned long)sn->ms.dwMemoryLoad, (unsigned long)(sn->ms.dwAvailPhys / 1024),
      private_kib());
    if (sn->req_ok) {
        o(" free=%lu cache=%lu commit=%lu po=%lu sw=%lu",
          (unsigned long)sn->v[ix->free_i], (unsigned long)sn->v[ix->cache_i],
          (unsigned long)sn->v[ix->commit_i], (unsigned long)sn->v[ix->po_i],
          (unsigned long)sn->v[ix->swuse_i]);
    } else {
        o(" req_ok=0");
    }
    o_opt_counter("pi", ix->pi_i, sn);
    o_opt_counter("disc", ix->disc_i, sn);
    o_opt_counter("vcur", ix->vcur_i, sn);
    o_opt_counter("vlru", ix->vlru_i, sn);
    o_opt_counter("vrand", ix->vrand_i, sn);
    o_opt_counter("vfail", ix->vfail_i, sn);
    o("\n");
}

static void resp_probe(const char *label)
{
    unsigned long vals[50];
    int n = 0, i, j;
    DWORD start = GetTickCount();
    LARGE_INTEGER qa, qb;
    unsigned long tmp, med, p90;
    for (i = 0; i < 50; i++) {
        if ((GetTickCount() - start) >= 5000UL)
            break;
        QueryPerformanceCounter(&qa);
        Sleep(1);
        QueryPerformanceCounter(&qb);
        vals[n++] = qpc_us(qa.QuadPart, qb.QuadPart);
    }
    for (i = 1; i < n; i++) {
        tmp = vals[i];
        j = i - 1;
        while (j >= 0 && vals[j] > tmp) {
            vals[j + 1] = vals[j];
            j--;
        }
        vals[j + 1] = tmp;
    }
    if (n == 0) {
        o("resp %s: n=0\n", label);
        return;
    }
    med = vals[n / 2];
    p90 = vals[(n * 9) / 10 >= n ? n - 1 : (n * 9) / 10];
    o("resp %s: n=%d min_us=%lu med_us=%lu p90_us=%lu max_us=%lu wall_ms=%lu\n",
      label, n, vals[0], med, p90, vals[n - 1], (unsigned long)(GetTickCount() - start));
}

static void run_touch_experiment(void)
{
    MEMORYSTATUS base_ms[5];
    DWORD base_v[5][MAXC];
    unsigned char base_valid[5][MAXC];
    touch_idx ix;
    touch_snap sn;
    void *blocks[TOUCH_MAX_BLOCKS];
    int nblk = 0, i, step, max_steps, last_clean = 0, keep;
    char lbl[16];
    const char *fail = NULL;
    const char *stop_reason = "target_reached";
    unsigned long total_phys, free0, cache0, cmin0, po0, sw0;
    unsigned long reclaim, quarter_r, cache_add, target_bytes;
    unsigned long p2_t0, step_us, off, po_delta, sw_delta, rt_us;
    LARGE_INTEGER qa, qb;
    void *p;
    volatile unsigned char *vp;

    memset(blocks, 0, sizeof(blocks));
    memset(&ix, 0, sizeof(ix));

    /* Phase 0: 5 baseline samples, 200 ms apart */
    for (i = 0; i < 5; i++) {
        if (i > 0)
            Sleep(200);
        sprintf(lbl, "base%d", i);
        sample_cap(lbl, &base_ms[i], base_v[i], base_valid[i]);
    }

    /* Phase 1: verify counter availability, units and stability before any touch */
    ix.free_i = find_counter("VMM\\cpgFree");
    ix.cache_i = find_counter("VMM\\cpgDiskcache");
    ix.cmin_i = find_counter("VMM\\cpgDiskcacheMin");
    ix.commit_i = find_counter("VMM\\cpgCommit");
    ix.po_i = find_counter("VMM\\cPageOuts");
    ix.swuse_i = find_counter("VMM\\cpgSwapfileInUse");
    ix.swsize_i = find_counter("VMM\\cpgSwapfile");
    ix.pi_i = find_counter("VMM\\cPageIns");
    ix.disc_i = find_counter("VMM\\cDiscards");
    ix.vcur_i = find_counter("VCACHE\\cCurPages");
    ix.vmin_i = find_counter("VCACHE\\cMinPages");
    ix.vlru_i = find_counter("VCACHE\\LRURecycles");
    ix.vrand_i = find_counter("VCACHE\\RandomRecycles");
    ix.vfail_i = find_counter("VCACHE\\FailedRecycles");

    o("touch indices: free=%d cache=%d cmin=%d commit=%d po=%d swuse=%d swsize=%d vcur=%d vmin=%d\n",
      ix.free_i, ix.cache_i, ix.cmin_i, ix.commit_i, ix.po_i, ix.swuse_i,
      ix.swsize_i, ix.vcur_i, ix.vmin_i);

    if (qpf_hz <= 0)
        fail = "QueryPerformanceFrequency unavailable";
    else if (!perf_ok)
        fail = "PerfStats interface unavailable";
    else if (ix.free_i < 0 || ix.cache_i < 0 || ix.cmin_i < 0 ||
             ix.commit_i < 0 || ix.po_i < 0 || ix.swuse_i < 0)
        fail = "required VMM counters missing";
    else {
        total_phys = (unsigned long)base_ms[4].dwTotalPhys;
        if (total_phys == 0)
            fail = "dwTotalPhys is zero";
        for (i = 0; !fail && i < 5; i++) {
            if (!base_valid[i][ix.free_i] || !base_valid[i][ix.cache_i] ||
                !base_valid[i][ix.cmin_i] || !base_valid[i][ix.commit_i] ||
                !base_valid[i][ix.po_i] || !base_valid[i][ix.swuse_i]) {
                fail = "required counter read failed in baseline";
                break;
            }
            if ((unsigned long)base_v[i][ix.free_i] > total_phys) {
                fail = "cpgFree exceeds dwTotalPhys";
                break;
            }
            if (diff_ul((unsigned long)base_v[i][ix.free_i], (unsigned long)base_ms[i].dwAvailPhys) > 262144UL) {
                fail = "cpgFree disagrees with dwAvailPhys by >256 KiB";
                break;
            }
            if ((unsigned long)base_v[i][ix.cache_i] < (unsigned long)base_v[i][ix.cmin_i]) {
                fail = "cpgDiskcache below cpgDiskcacheMin";
                break;
            }
            if ((unsigned long)base_v[i][ix.cache_i] > total_phys) {
                fail = "cpgDiskcache exceeds dwTotalPhys";
                break;
            }
            if (i > 0 && (unsigned long)base_v[i][ix.po_i] < (unsigned long)base_v[i - 1][ix.po_i]) {
                fail = "cPageOuts decreased during baseline";
                break;
            }
        }
        if (!fail && ix.vcur_i >= 0 && base_valid[4][ix.vcur_i]) {
            if ((unsigned long)base_v[4][ix.vcur_i] > total_phys / 4096UL ||
                diff_ul((unsigned long)base_v[4][ix.vcur_i] * 4096UL,
                        (unsigned long)base_v[4][ix.cache_i]) > 65536UL)
                fail = "VCACHE cCurPages*4096 disagrees with VMM cpgDiskcache";
        }
        if (!fail && ix.vmin_i >= 0 && base_valid[4][ix.vmin_i]) {
            if ((unsigned long)base_v[4][ix.vmin_i] > total_phys / 4096UL ||
                diff_ul((unsigned long)base_v[4][ix.vmin_i] * 4096UL,
                        (unsigned long)base_v[4][ix.cmin_i]) > 65536UL)
                fail = "VCACHE cMinPages*4096 disagrees with VMM cpgDiskcacheMin";
        }
        if (!fail && ix.swsize_i >= 0 && base_valid[4][ix.swsize_i]) {
            if (((unsigned long)base_v[4][ix.swsize_i] & 4095UL) != 0)
                fail = "cpgSwapfile not page-aligned bytes";
            else if ((unsigned long)base_v[4][ix.swuse_i] > (unsigned long)base_v[4][ix.swsize_i])
                fail = "cpgSwapfileInUse exceeds cpgSwapfile";
        }
        if (!fail && ((unsigned long)base_v[4][ix.po_i] - (unsigned long)base_v[0][ix.po_i]) > 16UL)
            fail = "system actively paging during idle baseline (cPageOuts)";
        if (!fail && (unsigned long)base_v[4][ix.swuse_i] > (unsigned long)base_v[0][ix.swuse_i] &&
            ((unsigned long)base_v[4][ix.swuse_i] - (unsigned long)base_v[0][ix.swuse_i]) > 65536UL)
            fail = "swapfile usage rising during idle baseline";
    }

    if (fail) {
        o("precheck FAIL: %s (no memory touched)\n", fail);
        return;
    }

    free0 = (unsigned long)base_v[4][ix.free_i];
    cache0 = (unsigned long)base_v[4][ix.cache_i];
    cmin0 = (unsigned long)base_v[4][ix.cmin_i];
    po0 = (unsigned long)base_v[4][ix.po_i];
    sw0 = (unsigned long)base_v[4][ix.swuse_i];
    reclaim = cache0 - cmin0;

    if (reclaim < TOUCH_MIN_RECLAIM) {
        o("precheck SKIP: reclaimable cache R=%lu B (< 8 MiB); no memory touched\n", reclaim);
        return;
    }

    quarter_r = reclaim / 4UL;
    cache_add = quarter_r < TOUCH_OVER_FREE_CAP ? quarter_r : TOUCH_OVER_FREE_CAP;
    if (free0 >= TOUCH_MAX_BYTES || cache_add >= TOUCH_MAX_BYTES - free0)
        target_bytes = TOUCH_MAX_BYTES;
    else
        target_bytes = free0 + cache_add;
    max_steps = (int)(target_bytes / TOUCH_STEP);
    if (max_steps > TOUCH_MAX_BLOCKS)
        max_steps = TOUCH_MAX_BLOCKS;

    o("precheck OK: free=%lu cache=%lu cmin=%lu R=%lu target=%lu max_steps=%d po0=%lu sw0=%lu\n",
      free0, cache0, cmin0, reclaim, target_bytes, max_steps, po0, sw0);
    if (max_steps <= 0) {
        o("precheck SKIP: max_steps=0 (no memory touched)\n");
        return;
    }

    /* Phase 2: grow in 512 KiB increments, touching every 4 KiB page */
    p2_t0 = GetTickCount();
    for (step = 1; step <= max_steps; step++) {
        if ((GetTickCount() - p2_t0) >= TOUCH_STOP_GROW_MS) {
            stop_reason = "timeout_20s";
            break;
        }
        QueryPerformanceCounter(&qa);
        p = VirtualAlloc(NULL, TOUCH_STEP, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        if (!p) {
            o("phase2 alloc_failed at step %d, error %lu\n", step, (unsigned long)GetLastError());
            stop_reason = "alloc_failed";
            break;
        }
        vp = (volatile unsigned char *)p;
        for (off = 0; off < TOUCH_STEP; off += 4096UL)
            vp[off] = (unsigned char)((step + (off >> 12)) ^ 0x5A);
        QueryPerformanceCounter(&qb);
        step_us = qpc_us(qa.QuadPart, qb.QuadPart);
        blocks[nblk++] = p;

        sample_t("grow", step, (unsigned long)nblk * 512UL, step_us, &ix, &sn);
        if (!sn.req_ok) {
            stop_reason = "counter_read_failed";
            break;
        }
        if ((unsigned long)sn.v[ix.po_i] < po0) {
            stop_reason = "pageouts_underflow";
            break;
        }
        po_delta = (unsigned long)sn.v[ix.po_i] - po0;
        sw_delta = (unsigned long)sn.v[ix.swuse_i] > sw0 ? ((unsigned long)sn.v[ix.swuse_i] - sw0) : 0UL;
        if (po_delta > TOUCH_STOP_PAGEOUTS) {
            stop_reason = "pageouts>64";
            break;
        }
        if (sw_delta > TOUCH_STOP_SWAP_BYTES) {
            stop_reason = "swap_in_use>256KiB";
            break;
        }
        if (step_us > TOUCH_STOP_STEP_US) {
            stop_reason = "step>250ms";
            break;
        }
        if ((GetTickCount() - p2_t0) >= TOUCH_STOP_GROW_MS) {
            last_clean = nblk;
            stop_reason = "timeout_20s";
            break;
        }
        last_clean = nblk;
    }
    o("phase2 END: steps=%d touched_kib=%lu last_clean=%d stop=%s elapsed_ms=%lu\n",
      nblk, (unsigned long)nblk * 512UL, last_clean, stop_reason,
      (unsigned long)(GetTickCount() - p2_t0));

    /* Phase 3: hold for ~2 s + responsiveness probe */
    sample("hold0");
    for (i = 0; i < 3; i++) {
        Sleep(500);
        sample_t("hold", nblk, (unsigned long)nblk * 512UL, 0, &ix, &sn);
    }
    resp_probe("hold");

    /* Phase 4: adaptive reduction (partial release) and 2 s observation */
    if (!strcmp(stop_reason, "target_reached"))
        keep = nblk / 2;
    else
        keep = last_clean;
    if (keep < 0)
        keep = 0;
    if (keep > nblk)
        keep = nblk;
    for (i = nblk - 1; i >= keep; i--) {
        if (blocks[i]) {
            VirtualFree(blocks[i], 0, MEM_RELEASE);
            blocks[i] = NULL;
        }
    }
    o("phase4 REDUCE: kept=%d kept_kib=%lu freed_kib=%lu\n",
      keep, (unsigned long)keep * 512UL, (unsigned long)(nblk - keep) * 512UL);
    nblk = keep;
    sample_t("adapt0", nblk, (unsigned long)nblk * 512UL, 0, &ix, &sn);
    for (i = 0; i < 4; i++) {
        Sleep(500);
        sample_t("adapt", nblk, (unsigned long)nblk * 512UL, 0, &ix, &sn);
    }
    sample("adapt_end");

    /* Phase 5: full release and 10 s observation */
    for (i = nblk - 1; i >= 0; i--) {
        if (blocks[i]) {
            VirtualFree(blocks[i], 0, MEM_RELEASE);
            blocks[i] = NULL;
        }
    }
    nblk = 0;
    o("phase5 RELEASE: all blocks freed\n");
    sample_t("rel+0s", 0, 0, 0, &ix, &sn);
    Sleep(500);
    sample_t("rel+0.5s", 0, 0, 0, &ix, &sn);
    Sleep(500);
    sample_t("rel+1s", 0, 0, 0, &ix, &sn);
    Sleep(1000);
    sample_t("rel+2s", 0, 0, 0, &ix, &sn);
    Sleep(3000);
    sample_t("rel+5s", 0, 0, 0, &ix, &sn);
    Sleep(5000);
    sample("rel+10s");

    /* Phase 6: post-release responsiveness + 1 MiB re-touch fault-in cost */
    resp_probe("post");
    QueryPerformanceCounter(&qa);
    p = VirtualAlloc(NULL, 1024UL * 1024UL, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (p) {
        vp = (volatile unsigned char *)p;
        for (off = 0; off < 1024UL * 1024UL; off += 4096UL)
            vp[off] = (unsigned char)((off >> 12) ^ 0xA5);
        QueryPerformanceCounter(&qb);
        rt_us = qpc_us(qa.QuadPart, qb.QuadPart);
        o("retouch 1MiB: ok us=%lu\n", rt_us);
        sample_t("retouch", 2, 1024UL, rt_us, &ix, &sn);
        VirtualFree(p, 0, MEM_RELEASE);
    } else {
        o("retouch 1MiB: fail err=%lu\n", (unsigned long)GetLastError());
    }
    sample("end");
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
    LARGE_INTEGER qpf;
    HANDLE f;
    DWORD wr;
    int i, touch_mode = 0;
    if (argc == 2 && !strcmp(argv[1], "--idle"))
        return 0;
    if (argc < 2) {
        fprintf(stderr, "usage: memdiag OUT.TXT [--touch | CHILD COMMAND LINE...]\n");
        return 2;
    }
    if (argc == 3 && !strcmp(argv[2], "--touch"))
        touch_mode = 1;
    t0 = GetTickCount();
    if (QueryPerformanceFrequency(&qpf) && qpf.QuadPart > 0)
        qpf_hz = qpf.QuadPart;
    else
        qpf_hz = 0;
    v.dwOSVersionInfoSize = sizeof(v);
    GetVersionExA(&v);
    o("# Splitweb memdiag 1\n");
    if (touch_mode)
        o("mode: touch\n");
    o("windows %lu.%lu build %lu platform %lu; uptime %lu s\n", (unsigned long)v.dwMajorVersion,
      (unsigned long)v.dwMinorVersion, (unsigned long)(v.dwBuildNumber & 0xFFFF),
      (unsigned long)v.dwPlatformId, (unsigned long)(t0 / 1000UL));
    {
        MEMORYSTATUS ms;
        ms.dwLength = sizeof(ms);
        GlobalMemoryStatus(&ms);
        o("total physical %lu KiB, total virtual %lu KiB; qpf %lu Hz\n",
          (unsigned long)(ms.dwTotalPhys / 1024), (unsigned long)(ms.dwTotalVirtual / 1024),
          (unsigned long)qpf_hz);
    }
    o("units: KiB except counters (raw PerfStats DWORD values)\n");
    enumerate();
    if (ncounter) {
        perf_ok = perf_query("PerfStats\\StartStat", NULL) > 0;
        o("perfstats: %d counters, start %s\n", ncounter, perf_ok ? "ok" : "failed");
    }
    if (touch_mode) {
        run_touch_experiment();
    } else {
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
