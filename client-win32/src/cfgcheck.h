/* Splitweb Win32 client: checks of the connection settings (cfgcheck.c). */
#ifndef CFGCHECK_H
#define CFGCHECK_H

#define CFG_SERVER_MAX 253    /* a DNS name; G.server has room for it */
#define CFG_HOME_MAX   2048   /* as the address bar (SWW_URL_MAX) */

/* Each returns 0 if the value is valid, else a message for the user. */
const char *cfg_check_server(const char *s);
const char *cfg_check_port(const char *s, unsigned *port);   /* 1-65535 */
const char *cfg_check_home(const char *s);                   /* may be empty */

#endif
