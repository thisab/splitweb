/* Splitweb Win32 client: checks of the connection settings (the Settings
 * dialog and SPLITWEB.INI). Portable C89 without Windows calls, so that it
 * is tested on the host (tests/test_cfgcheck.c).
 *
 * These are the Splitweb server's endpoint, never a website's address. */
#include "cfgcheck.h"

static int digit(int c)
{
    return c >= '0' && c <= '9';
}

static int alnum(int c)
{
    return digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

/* a dotted IPv4 address: four decimal numbers 0-255 */
static int dotted(const char *s)
{
    int parts = 0;
    while (*s) {
        unsigned v = 0, n = 0;
        while (digit(*s) && n < 4) {
            v = v * 10 + (unsigned)(*s++ - '0');
            n++;
        }
        if (n == 0 || n > 3 || v > 255)
            return 0;
        parts++;
        if (*s == '.' && parts < 4 && s[1])
            s++;
        else if (*s)
            return 0;
    }
    return parts == 4;
}

const char *cfg_check_server(const char *s)
{
    const char *p;
    int all_numeric = 1, len = 0, label = 0;
    if (!s || !*s)
        return "Enter the Splitweb server's name or IP address.";
    for (p = s; *p; p++) {
        len++;
        if (!digit(*p) && *p != '.')
            all_numeric = 0;
    }
    if (len > CFG_SERVER_MAX)
        return "The server name is too long.";
    if (all_numeric)
        return dotted(s) ? 0 : "This is not a valid IPv4 address (four numbers 0-255, such as 192.0.2.10).";
    /* a host name: labels of letters, digits and hyphens, 1-63 characters,
       not starting or ending with a hyphen */
    for (p = s; ; p++) {
        if (*p == '.' || !*p) {
            if (label == 0 || p[-1] == '-')
                return "This is not a valid host name (letters, digits, hyphens and dots).";
            if (!*p)
                break;
            label = 0;
        } else {
            if (!alnum(*p) && *p != '-')
                return "This is not a valid host name (letters, digits, hyphens and dots).";
            if (label == 0 && *p == '-')
                return "This is not a valid host name (letters, digits, hyphens and dots).";
            if (++label > 63)
                return "A part of the host name is longer than 63 characters.";
        }
    }
    return 0;
}

const char *cfg_check_port(const char *s, unsigned *port)
{
    unsigned long v = 0;
    int n = 0;
    if (!s || !*s)
        return "Enter the server's TCP port (1-65535; the development default is 8091).";
    while (digit(*s) && n < 6) {
        v = v * 10 + (unsigned long)(*s++ - '0');
        n++;
    }
    if (*s || n > 5 || v < 1 || v > 65535UL)
        return "The port must be a number from 1 to 65535.";
    *port = (unsigned)v;
    return 0;
}

const char *cfg_check_home(const char *s)
{
    unsigned long n = 0;
    for (; s && *s; s++) {
        if ((unsigned char)*s < 0x20 || *s == 0x7F)
            return "The home page contains a control character.";
        if (++n > CFG_HOME_MAX)
            return "The home page address is too long.";
    }
    return 0;
}
