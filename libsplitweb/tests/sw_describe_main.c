/* Command-line front end to the test describer, for differential testing
 * against the Python reference (tests/differential.py). Test tool only.
 *
 *   sw_describe FILE      FILE is a fuzz-format input (fuzz_decoder.c):
 *                         prints the C description of its stream
 *   sw_describe --session FILE
 *                         the same through a session (sw_fuzz_session)
 *   sw_describe --filter  reads a description on stdin and prints it without
 *                         the checks deferred to milestone 2.5b */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "splitweb.h"
#include "describe.h"
#include "testalloc.h"

static char *slurp(FILE *f, unsigned long *n)
{
    size_t cap = 4096, len = 0, r;
    char *b = (char *)malloc(cap + 1), *nb;
    if (!b)
        return 0;
    while ((r = fread(b + len, 1, cap - len, f)) > 0) {
        len += r;
        if (len == cap) {
            nb = (char *)realloc(b, cap * 2 + 1);
            if (!nb) {
                free(b);
                return 0;
            }
            b = nb;
            cap *= 2;
        }
    }
    b[len] = 0;
    *n = (unsigned long)len;
    return b;
}

int main(int argc, char **argv)
{
    unsigned long n;
    char *in, *out;
    if (argc == 2 && strcmp(argv[1], "--filter") == 0) {
        int removed;
        in = slurp(stdin, &n);
        if (!in)
            return 2;
        out = sw_filter_deferred(in, &removed);
        if (!out)
            return 2;
        fputs(out, stdout);
        free(out);
        free(in);
        return 0;
    }
    if (argc == 2 || (argc == 3 && strcmp(argv[1], "--session") == 0)) {
        FILE *f = fopen(argv[argc - 1], "rb");
        static unsigned char fonts[512];
        sw_session_params sp;
        sw_params p;
        sw_testalloc t;
        sw_allocator a;
        sw_feed_plan plan;
        int st;
        if (!f)
            return 2;
        in = slurp(f, &n);
        fclose(f);
        if (!in || n < 2)
            return 2;
        sw_testalloc_init(&t, &a);
        plan.mode = SW_FEED_WHOLE;
        plan.seed = 0;
        plan.max_chunk = 0;
        if (argc == 3) {
            sw_fuzz_session((const unsigned char *)in, &sp, fonts, sizeof(fonts));
            out = sw_describe_session((const unsigned char *)in + 2, n - 2, &sp, &a, &plan, &st, 0);
        } else {
            sw_fuzz_params((const unsigned char *)in, &p);
            out = sw_describe((const unsigned char *)in + 2, n - 2, &p, &a, &plan, &st);
        }
        if (!out)
            return 2;
        fputs(out, stdout);
        free(out);
        free(in);
        return 0;
    }
    fputs("usage: sw_describe [--session] FILE | sw_describe --filter\n", stderr);
    return 2;
}
