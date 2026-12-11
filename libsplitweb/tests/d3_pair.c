/* d3_pair: tiny Win32 launcher to run two benchmark executables back-to-back
 * in a chosen order (AB or BA) within one W9xRunner job and combine their
 * summary files into one buffered report. Win95 APIs only (CreateProcessA,
 * WaitForSingleObject, GetExitCodeProcess, CloseHandle). */
#include <stdio.h>
#include <string.h>
#include <windows.h>

static int run_exe(const char *cmd)
{
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    DWORD rc = 1;
    char buf[256];
    if (strlen(cmd) >= sizeof(buf))
        return 2;
    strcpy(buf, cmd);
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    memset(&pi, 0, sizeof(pi));
    if (!CreateProcessA(NULL, buf, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        fprintf(stderr, "CreateProcessA failed for: %s (err %lu)\n", cmd, (unsigned long)GetLastError());
        return 2;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &rc);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return (int)rc;
}

static int append_file(FILE *out, const char *path)
{
    FILE *in = fopen(path, "rb");
    char buf[4096];
    size_t n;
    if (!in)
        return 0;
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0)
        fwrite(buf, 1, n, out);
    fclose(in);
    return 1;
}

int main(int argc, char **argv)
{
    int rc1, rc2;
    FILE *out;
    const char *first, *second, *out_path;
    char cmd1[200], cmd2[200];

    if (argc != 4) {
        fprintf(stderr, "usage: d3_pair FIRST.EXE SECOND.EXE OUT.TXT\n");
        return 2;
    }
    first = argv[1];
    second = argv[2];
    out_path = argv[3];

    sprintf(cmd1, "%s D3BENCH.DAT D3_OUT1.TXT", first);
    sprintf(cmd2, "%s D3BENCH.DAT D3_OUT2.TXT", second);

    rc1 = run_exe(cmd1);
    if (rc1 != 0) {
        fprintf(stderr, "first failed: %s (rc=%d)\n", first, rc1);
        return rc1;
    }
    rc2 = run_exe(cmd2);
    if (rc2 != 0) {
        fprintf(stderr, "second failed: %s (rc=%d)\n", second, rc2);
        return rc2;
    }

    out = fopen(out_path, "wb");
    if (!out)
        return 2;
    fprintf(out, "=== D3 PAIRED RUN: %s -> %s ===\n", first, second);
    append_file(out, "D3_OUT1.TXT");
    fprintf(out, "\n=== SECOND ===\n");
    append_file(out, "D3_OUT2.TXT");
    fclose(out);
    return 0;
}
