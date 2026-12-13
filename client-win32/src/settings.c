/* Splitweb Win32 client: the Connection settings dialog (D-089).
 *
 * The Splitweb server's endpoint (transport, server, port) and the optional
 * home page, saved in [network] of SPLITWEB.INI. The endpoint is not a
 * website: websites are typed in the address bar, and the server fetches
 * them. The dialog is built in memory (DialogBoxIndirectParamA, standard
 * USER32 controls), so the program needs no resource compiler.
 *
 * Only the transports this version has can be chosen: the development
 * plaintext channel, marked as not encrypted, or none (local fixtures). The
 * secure transport is shown as not available. */
#include <string.h>
#include "sw_win.h"
#include "cfgcheck.h"

#define IDC_TRANSPORT 201
#define IDC_NOTE      202
#define IDC_SERVER    203
#define IDC_PORT      204
#define IDC_HOME      205
#define IDC_ERROR     207

#define TIMER_TEST    77     /* test mode: the script answers the dialog */

/* the controls with identifiers, for test mode's measurement (0-terminated) */
const int settings_item_ids[] = { IDC_TRANSPORT, IDC_NOTE, IDC_SERVER, IDC_PORT, IDC_HOME, IDC_ERROR, IDOK, IDCANCEL, 0 };

/* the dialog's result, applied after it closes */
static struct {
    int plaintext;
    char server[CFG_SERVER_MAX + 1];
    char port[8];
    char home[SWW_URL_MAX + 1];
    unsigned portnum;
} R;

/* ----------------------------------------------- an in-memory template */

static DWORD tpl[640];       /* DWORD-aligned, as DLGTEMPLATE must be */
static WORD *wp;

static void w16(unsigned v)
{
    *wp++ = (WORD)v;
}

static void w32(DWORD v)
{
    w16((unsigned)(v & 0xFFFF));
    w16((unsigned)(v >> 16));
}

static void wstr(const char *s)
{
    do
        w16((unsigned char)*s);
    while (*s++);
}

/* one control: class atom 0x80 button, 0x81 edit, 0x82 static, 0x85 combo box */
static void item(DWORD style, int x, int y, int cx, int cy, unsigned id, unsigned atom, const char *text)
{
    if ((unsigned long)wp & 2)
        w16(0);                                 /* DWORD alignment */
    w32(style | WS_CHILD | WS_VISIBLE);
    w32(0);
    w16((unsigned)x);
    w16((unsigned)y);
    w16((unsigned)cx);
    w16((unsigned)cy);
    w16(id);
    w16(0xFFFF);
    w16(atom);
    wstr(text);
    w16(0);                                     /* no creation data */
}

static LPCDLGTEMPLATEA build(void)
{
    WORD *count;
    wp = (WORD *)tpl;
    w32(DS_MODALFRAME | DS_SETFONT | WS_POPUP | WS_CAPTION | WS_SYSMENU);
    w32(0);
    count = wp;
    w16(0);
    w16(0);
    w16(0);
    w16(266);
    w16(168);
    w16(0);                                     /* no menu */
    w16(0);                                     /* the standard class */
    wstr("Connection settings");
    w16(8);
    wstr("MS Sans Serif");
    item(SS_LEFT, 7, 9, 62, 8, 0xFFFF, 0x82, "&Transport:");
    item(CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 72, 7, 187, 60, IDC_TRANSPORT, 0x85, "");
    item(SS_LEFT | SS_NOPREFIX, 72, 23, 187, 18, IDC_NOTE, 0x82, "");
    item(SS_LEFT, 7, 46, 62, 8, 0xFFFF, 0x82, "Splitweb &server:");
    item(ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP, 72, 44, 187, 12, IDC_SERVER, 0x81, "");
    item(SS_LEFT, 7, 62, 62, 8, 0xFFFF, 0x82, "&Port:");
    item(ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP, 72, 60, 34, 12, IDC_PORT, 0x81, "");
    item(SS_LEFT | SS_NOPREFIX, 112, 62, 147, 8, 0xFFFF, 0x82, "the server's port, not a website's");
    item(SS_LEFT, 7, 78, 62, 8, 0xFFFF, 0x82, "&Home page:");
    item(ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP, 72, 76, 187, 12, IDC_HOME, 0x81, "");
    item(SS_LEFT | SS_NOPREFIX, 72, 90, 187, 8, 0xFFFF, 0x82, "optional: requested when the program starts");
    item(SS_LEFT | SS_NOPREFIX, 7, 104, 252, 18, 0xFFFF, 0x82,
         "Websites are typed in the address bar; the server fetches them. "
         "Secure transport (default port 8090): not available in this version.");
    item(SS_LEFT | SS_NOPREFIX, 7, 126, 252, 18, IDC_ERROR, 0x82, "");
    item(BS_DEFPUSHBUTTON | WS_TABSTOP, 153, 148, 50, 14, IDOK, 0x80, "OK");
    item(BS_PUSHBUTTON | WS_TABSTOP, 209, 148, 50, 14, IDCANCEL, 0x80, "Cancel");
    *count = 15;
    return (LPCDLGTEMPLATEA)tpl;
}

/* ------------------------------------------------------------- dialog */

static void note(HWND d)
{
    int plain = SendDlgItemMessageA(d, IDC_TRANSPORT, CB_GETCURSEL, 0, 0) == 0;
    SetDlgItemTextA(d, IDC_NOTE, plain
                    ? "NOT ENCRYPTED: for development on an isolated network only. Default port 8091."
                    : "No connection: addresses are looked up in the local fixtures of the INI file.");
    EnableWindow(GetDlgItem(d, IDC_SERVER), plain);
    EnableWindow(GetDlgItem(d, IDC_PORT), plain);
    EnableWindow(GetDlgItem(d, IDC_HOME), plain);
}

static int field(HWND d, int id, char *out, int cap)
{
    int n = GetDlgItemTextA(d, id, out, cap);
    out[n] = 0;
    return n;
}

static int check(HWND d)
{
    const char *e = 0;
    int bad = 0;
    R.plaintext = SendDlgItemMessageA(d, IDC_TRANSPORT, CB_GETCURSEL, 0, 0) == 0;
    field(d, IDC_SERVER, R.server, sizeof(R.server));
    field(d, IDC_PORT, R.port, sizeof(R.port));
    field(d, IDC_HOME, R.home, sizeof(R.home));
    if (R.plaintext) {
        if ((e = cfg_check_server(R.server)) != 0)
            bad = IDC_SERVER;
        else if ((e = cfg_check_port(R.port, &R.portnum)) != 0)
            bad = IDC_PORT;
        else if ((e = cfg_check_home(R.home)) != 0)
            bad = IDC_HOME;
    } else {
        /* no transport: the endpoint is kept for later, and only if valid */
        if (cfg_check_server(R.server))
            lstrcpyA(R.server, G.server[0] && !cfg_check_server(G.server) ? G.server : "127.0.0.1");
        if (cfg_check_port(R.port, &R.portnum))
            R.portnum = G.port ? G.port : 8091;
    }
    if (e) {
        SetDlgItemTextA(d, IDC_ERROR, e);
        log_line("settings: rejected: %s", e);
        MessageBeep(MB_ICONEXCLAMATION);
        SetFocus(GetDlgItem(d, bad));
        SendDlgItemMessageA(d, bad, EM_SETSEL, 0, -1);
        return 0;
    }
    return 1;
}

/* An endpoint change closes the session: an open download is asked about. */
static int download_ok(HWND d)
{
    int changed = R.plaintext != G.net || lstrcmpiA(R.server, G.server) || R.portnum != G.port;
    if (!changed || !dl_active() || G.net_state == NET_IDLE)
        return 1;
    if (G.test)
        return test_settings_confirm();
    return MessageBoxA(d, "A download is in progress. Changing the connection closes the session: the "
                       "download stops, and what was received is kept in its partial file.\n\n"
                       "Change the connection now?", "Connection settings",
                       MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES;
}

static BOOL CALLBACK settings_proc(HWND d, UINT m, WPARAM w, LPARAM l)
{
    char port[8];
    (void)l;
    switch (m) {
    case WM_INITDIALOG:
        SendDlgItemMessageA(d, IDC_TRANSPORT, CB_ADDSTRING, 0, (LPARAM)"Development plaintext (not encrypted)");
        SendDlgItemMessageA(d, IDC_TRANSPORT, CB_ADDSTRING, 0, (LPARAM)"None: local fixtures only");
        SendDlgItemMessageA(d, IDC_TRANSPORT, CB_SETCURSEL, G.net || G.net_refused ? 0 : 1, 0);
        SendDlgItemMessageA(d, IDC_SERVER, EM_LIMITTEXT, CFG_SERVER_MAX, 0);
        SendDlgItemMessageA(d, IDC_PORT, EM_LIMITTEXT, 5, 0);
        SendDlgItemMessageA(d, IDC_HOME, EM_LIMITTEXT, SWW_URL_MAX, 0);
        SetDlgItemTextA(d, IDC_SERVER, G.server);
        if (G.port)
            wsprintfA(port, "%u", (unsigned)G.port);
        else
            lstrcpyA(port, "8091");
        SetDlgItemTextA(d, IDC_PORT, port);
        SetDlgItemTextA(d, IDC_HOME, G.home);
        if (G.net_refused)
            SetDlgItemTextA(d, IDC_ERROR, G.cfg_error);
        note(d);
        if (G.test)
            SetTimer(d, TIMER_TEST, 300, NULL);
        return TRUE;
    case WM_TIMER:
        if (w == TIMER_TEST)
            test_settings_tick(d);
        return TRUE;
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case IDC_TRANSPORT:
            if (HIWORD(w) == CBN_SELCHANGE)
                note(d);
            return TRUE;
        case IDOK:
            if (check(d) && download_ok(d))
                EndDialog(d, 1);
            return TRUE;
        case IDCANCEL:
            EndDialog(d, 0);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/* Settings, Connection: 1 if new settings were applied. */
int settings_open(void)
{
    int r = DialogBoxIndirectParamA(G.inst, build(), G.frame, (DLGPROC)settings_proc, 0);
    if (r != 1) {
        log_line("settings: %s", r == 0 ? "cancelled" : "the dialog could not be shown");
        return 0;
    }
    net_apply_settings(R.plaintext, R.server, R.portnum, R.plaintext ? R.home : G.home);
    return 1;
}

/* For test mode: the dialog's fields, set as the user would. */
void settings_fill(HWND d, int plaintext, const char *server, const char *port, const char *home)
{
    SendDlgItemMessageA(d, IDC_TRANSPORT, CB_SETCURSEL, plaintext ? 0 : 1, 0);
    note(d);
    SetDlgItemTextA(d, IDC_SERVER, server);
    SetDlgItemTextA(d, IDC_PORT, port);
    SetDlgItemTextA(d, IDC_HOME, home);
}

void settings_error(HWND d, char *out, int cap)
{
    field(d, IDC_ERROR, out, cap);
}
