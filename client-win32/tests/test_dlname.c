/* Host test of dlname.c: make hosttest (any C89 compiler). */
#include <stdio.h>
#include <string.h>
#include "dlname.h"

static int fails, runs;

static void check(const char *in, unsigned long n, int high_ok, const char *want)
{
    char out[DL_NAME_MAX + 1];
    unsigned len = dl_clean_name((const unsigned char *)in, n, high_ok, out);
    runs++;
    if (strcmp(out, want) != 0 || len != strlen(out) || len == 0 || len > DL_NAME_MAX) {
        fails++;
        printf("FAIL: \"%.*s\" -> \"%s\" (%u), expected \"%s\"\n", (int)n, in, out, len, want);
    }
}

#define C(in, want) check(in, (unsigned long)strlen(in), 1, want)

int main(void)
{
    char longname[300], want[DL_NAME_MAX + 1];
    int i;
    C("file.bin", "file.bin");
    C("report 2026.PDF", "report 2026.PDF");
    /* 1. path components */
    C("..\\evil:\"name\".exe", "_name_.exe");
    C("/etc/passwd", "passwd");
    C("a/b\\c", "c");
    C("C:\\WINDOWS\\WIN.INI", "WIN.INI");
    C("dir/", DL_NAME_DEFAULT);
    C("..", DL_NAME_DEFAULT);
    /* 2. characters */
    C("x<y>z?|*.txt", "x_y_z___.txt");
    C("a\001b\177c", "a_b_c");
    C("tab\there", "tab_here");
    check("caf\351.txt", 8, 1, "caf\351.txt");
    check("caf\351.txt", 8, 0, "caf_.txt");
    check("nul\0byte", 8, 1, "nul_byte");
    /* 3. spaces and dots */
    C("   lead.txt", "lead.txt");
    C("trail.txt. . ", "trail.txt");
    C("   ", DL_NAME_DEFAULT);
    C("...", DL_NAME_DEFAULT);
    C(".profile", ".profile");
    /* 4. device names */
    C("CON", DL_NAME_DEFAULT);
    C("con.txt", DL_NAME_DEFAULT);
    C("Com1.log", DL_NAME_DEFAULT);
    C("lpt9", DL_NAME_DEFAULT);
    C("CLOCK$.dat", DL_NAME_DEFAULT);
    C("aux .c", DL_NAME_DEFAULT);
    C("x/nul", DL_NAME_DEFAULT);
    C("COM0", "COM0");
    C("COM10", "COM10");
    C("console.txt", "console.txt");
    C("nul_file", "nul_file");
    C("", DL_NAME_DEFAULT);
    /* 5. length */
    memset(longname, 'a', 250);
    strcpy(longname + 250, ".txt");
    memset(want, 'a', DL_NAME_MAX - 4);
    strcpy(want + DL_NAME_MAX - 4, ".txt");
    C(longname, want);
    memset(longname, 'b', 254);
    longname[254] = 0;
    memset(want, 'b', DL_NAME_MAX);
    want[DL_NAME_MAX] = 0;
    C(longname, want);
    /* an "extension" as long as the limit: plain truncation */
    longname[0] = 'c';
    longname[1] = '.';
    memset(longname + 2, 'd', 252);
    longname[254] = 0;
    memcpy(want, longname, DL_NAME_MAX);
    want[DL_NAME_MAX] = 0;
    C(longname, want);
    /* truncation that leaves trailing dots and spaces */
    for (i = 0; i < 260; i++)
        longname[i] = i < 195 ? 'e' : ' ';
    longname[260] = 0;
    memset(want, 'e', 195);
    want[195] = 0;
    C(longname, want);
    /* over 255 bytes: only the first 255 are considered */
    memset(longname, 'f', 299);
    longname[299] = 0;
    memset(want, 'f', DL_NAME_MAX);
    want[DL_NAME_MAX] = 0;
    check(longname, 299, 1, want);
    printf("dlname: %d checks, %d failed\n", runs, fails);
    return fails != 0;
}
