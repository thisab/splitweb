/* Host test of cfgcheck.c: make hosttest (any C89 compiler). */
#include <stdio.h>
#include <string.h>
#include "cfgcheck.h"

static int fails, runs;

static void server(const char *s, int ok)
{
    runs++;
    if ((cfg_check_server(s) == 0) != ok) {
        fails++;
        printf("FAIL: server \"%s\" should be %s\n", s, ok ? "valid" : "invalid");
    }
}

static void port(const char *s, unsigned want)
{
    unsigned got = 0;
    const char *e = cfg_check_port(s, &got);
    runs++;
    if (want ? (e != 0 || got != want) : e == 0) {
        fails++;
        printf("FAIL: port \"%s\": %s, %u\n", s, e ? e : "valid", got);
    }
}

int main(void)
{
    char longname[300];
    server("192.0.2.10", 1);
    server("127.0.0.1", 1);
    server("0.0.0.0", 1);
    server("255.255.255.255", 1);
    server("splitweb.example", 1);
    server("server-1", 1);
    server("a.b-c.example", 1);
    server("localhost", 1);
    server("", 0);
    server("256.1.1.1", 0);
    server("1.2.3", 0);
    server("1.2.3.4.5", 0);
    server("1..2.3", 0);
    server("1.2.3.", 0);
    server("01234.1.1.1", 0);
    server("bad host", 0);
    server("bad_host", 0);
    server("-host", 0);
    server("host-", 0);
    server("host..example", 0);
    server(".example", 0);
    server("example.", 0);
    server("http://example", 0);
    server("example:8091", 0);
    memset(longname, 'a', 64);
    longname[64] = 0;
    server(longname, 0);
    longname[63] = 0;
    server(longname, 1);
    memset(longname, 'b', 260);
    longname[260] = 0;
    server(longname, 0);
    port("8091", 8091);
    port("8090", 8090);
    port("1", 1);
    port("65535", 65535);
    port("08091", 8091);
    port("0", 0);
    port("65536", 0);
    port("99999", 0);
    port("123456", 0);
    port("", 0);
    port("-1", 0);
    port("80a", 0);
    port(" 80", 0);
    runs++;
    if (cfg_check_home("") || cfg_check_home("scene.invalid/page") || !cfg_check_home("a\tb")) {
        fails++;
        printf("FAIL: home\n");
    }
    printf("cfgcheck: %d checks, %d failed\n", runs, fails);
    return fails != 0;
}
