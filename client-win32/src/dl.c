/* Splitweb Win32 client: downloads (protocol 1.1, PROTOCOL.md 10.8, D-087;
 * docs/clients/win32.md, "Downloads").
 *
 * The decoder keeps the protocol state of the one open download (d.dl) and
 * checks every message; this file owns the user's choice and the file.
 *
 * - Every offer is answered from the message loop, never from inside the
 *   decoder: the Save dialog (or, in test mode, the script's answer) runs
 *   from a posted message, and the decoder goes on meanwhile. When the
 *   dialog returns, the offer is checked again: it may have been withdrawn
 *   or the session may have ended.
 * - Data goes from the input buffer to the partial file with one WriteFile
 *   per piece (at most 4 KiB), synchronously; credit is granted only for
 *   bytes written: 16 KiB with DOWNLOAD_ACCEPT, then 8 KiB at a time.
 * - The partial file is new (CREATE_NEW) next to the destination; it is
 *   moved into place when the download is complete. A cancellation by the
 *   user deletes it; a failure keeps it.
 * - A downloaded file is never opened or executed.
 *
 * The state is constant in size and nothing here allocates memory. */
#include <stdarg.h>
#include <stddef.h>
#include <string.h>
#include "sw_win.h"
#include "dlname.h"

#define CREDIT0   16384UL   /* DOWNLOAD_ACCEPT: the only credit not backed by data */
#define TOPUP     8192UL    /* DOWNLOAD_CREDIT once this much more is written */
#define MSG_ROOM  64UL      /* output room a download message needs */
#define SHOW_MS   250UL     /* progress shown at most this often */
#define SFX_MAX   8         /* ".part99", ".old99" */

/* the client's side; the protocol state is G.s->dec.dl */
#define P_NONE       0
#define P_OFFERED    1      /* the user has not chosen yet */
#define P_ACTIVE     2      /* writing the partial file */
#define P_CANCELLING 3      /* data is discarded until DOWNLOAD_END */

static struct {
    int phase;
    unsigned long serial;               /* the session of the download */
    sw_u32 id;
    int size_known;
    unsigned long size;                 /* if size_known: below 4 GiB */
    char name[DL_NAME_MAX + 1];         /* the cleaned suggestion */
    char url[201];                      /* for display */
    char dest[MAX_PATH], part[MAX_PATH], old[MAX_PATH];
    int dest_existed;                   /* the user confirmed replacing it */
    HANDLE file;                        /* the partial file, or 0 */
    unsigned long written, uncredited;
    int owe_accept, owe_cancel;         /* messages waiting for output room */
    sw_u8 cancel_reason;
    int user_cancel, write_failed;
    int dialog;                         /* the Save dialog is open */
    DWORD t_shown;
} D;

static char suggested[DL_NAME_MAX + 1]; /* the last cleaned suggestion (tests) */
static char fin_text[DL_NAME_MAX + 2 * MAX_PATH]; /* the download window's final detail */

/* the final detail for the download window: short, since the window shows
   the destination; the first letter capitalized */
static void fin(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(fin_text, fmt, ap);
    va_end(ap);
    if (fin_text[0] >= 'a' && fin_text[0] <= 'z')
        fin_text[0] = (char)(fin_text[0] - 'a' + 'A');
}

/* the file part of a path */
static const char *base(const char *path)
{
    const char *b = path;
    for (; *path; path++)
        if (*path == '\\' || *path == '/' || *path == ':')
            b = path + 1;
    return b;
}
static char lost[DL_NAME_MAX + 2 * MAX_PATH]; /* what a lost connection did to a download */

/* For net.c's "Disconnected" status: the download the connection took
   with it, if any (cleared once read). */
const char *dl_lost_note(void)
{
    static char out[sizeof(lost)];
    lstrcpyA(out, lost);
    lost[0] = 0;
    return out;
}

/* a download is open (offered, running or being cancelled) */
int dl_active(void)
{
    return D.phase != P_NONE;
}

const char *dl_suggested(void)
{
    return suggested;
}

/* ------------------------------------------------------------ display */

static void show(int now)
{
    if (!now && GetTickCount() - D.t_shown < SHOW_MS)
        return;
    D.t_shown = GetTickCount();
    if (D.phase == P_ACTIVE)
        dlw_progress(D.written, D.size_known, D.size, "Downloading ...");
    else if (D.phase == P_CANCELLING) {
        dlw_progress(D.written, D.size_known, D.size, D.user_cancel ? "Cancelling ..." : "Stopping ...");
        dlw_cancelling();
    }
}

void dl_tick(void)
{
    if (D.phase != P_NONE)
        show(0);
}

/* The download is over on this side: the window keeps the final state
   (the status strip's text), the script may go on. */
static void done(int outcome)
{
    if (D.phase == P_ACTIVE || D.phase == P_CANCELLING) {
        dlw_progress(D.written, D.size_known, D.size, "");
        dlw_final(outcome, outcome == DLW_CANCELLED ? "The partial file was deleted." : fin_text);
    }
    D.phase = P_NONE;
    D.owe_accept = D.owe_cancel = 0;
    G.net_events++;
    script_kick();
}

/* ----------------------------------------------------------- messages */

static int session_ok(void)
{
    return G.s && G.net_state == NET_READY && D.serial == G.session_serial;
}

static void send_accept(void)
{
    sw_writer w;
    sw_wide max;
    int rc;
    D.owe_accept = 1;
    if (!session_ok() || net_out_free() < MSG_ROOM)
        return;
    /* below 4 GiB: sizes and offsets fit this client's 32-bit file I/O */
    max.hi = 0;
    max.lo = 0xFFFFFFFFUL;
    net_writer_begin(&w);
    rc = sw_dl_accept(&G.s->dec, &w, (sw_u32)CREDIT0, max);
    if (rc == SW_OK && net_writer_end(&w, "DOWNLOAD_ACCEPT")) {
        D.owe_accept = 0;
        log_line("download %lu: DOWNLOAD_ACCEPT, credit %lu, max_size 4294967295", (unsigned long)D.id, CREDIT0);
    } else if (rc != SW_OK) {
        D.owe_accept = 0;
        log_line("download %lu: DOWNLOAD_ACCEPT refused by the library (%d)", (unsigned long)D.id, rc);
    }
}

static void send_cancel(sw_u8 reason)
{
    sw_writer w;
    int rc;
    D.owe_accept = 0;
    D.owe_cancel = 1;
    D.cancel_reason = reason;
    if (!session_ok() || net_out_free() < MSG_ROOM)
        return;
    net_writer_begin(&w);
    rc = sw_dl_cancel(&G.s->dec, &w, reason);
    if (rc == SW_OK && net_writer_end(&w, "DOWNLOAD_CANCEL")) {
        D.owe_cancel = 0;
        log_line("download %lu: DOWNLOAD_CANCEL, reason %u", (unsigned long)D.id, (unsigned)reason);
    } else if (rc != SW_OK) {
        D.owe_cancel = 0;   /* nothing open to cancel: DOWNLOAD_END crossed it */
    }
}

static void grant(void)
{
    sw_writer w;
    if (D.uncredited < TOPUP || D.phase != P_ACTIVE || D.owe_accept || !session_ok()
        || net_out_free() < MSG_ROOM)
        return;
    net_writer_begin(&w);
    if (sw_dl_credit(&G.s->dec, &w, (sw_u32)D.uncredited) == SW_OK
        && net_writer_end(&w, "DOWNLOAD_CREDIT"))
        D.uncredited = 0;
}

/* Messages that waited for room in the output buffer (FD_WRITE, ticks). */
void dl_flush(void)
{
    if (D.owe_cancel)
        send_cancel(D.cancel_reason);
    else if (D.owe_accept)
        send_accept();
    grant();
}

/* -------------------------------------------------------------- files */

static void close_file(void)
{
    if (D.file)
        CloseHandle(D.file);
    D.file = 0;
}

static int exists(const char *path)
{
    return GetFileAttributesA(path) != 0xFFFFFFFFUL;
}

/* path + suffix k (k = 0: ".part", then ".part2" ...), if it fits */
static int with_suffix(char *out, const char *path, const char *sfx, int k)
{
    if (lstrlenA(path) + SFX_MAX >= MAX_PATH)
        return 0;
    if (k)
        wsprintfA(out, "%s%s%d", path, sfx, k + 1);
    else
        wsprintfA(out, "%s%s", path, sfx);
    return 1;
}

/* A new partial file next to the destination: CREATE_NEW never replaces. */
static int create_part(void)
{
    int k;
    for (k = 0; k < 99; k++) {
        HANDLE h;
        if (!with_suffix(D.part, D.dest, ".part", k))
            return 0;
        h = CreateFileA(D.part, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            D.file = h;
            return 1;
        }
        if (GetLastError() != ERROR_FILE_EXISTS && GetLastError() != ERROR_ALREADY_EXISTS)
            return 0;
    }
    return 0;
}

/* The partial file is not wanted: it is this download's own. */
static void delete_part(void)
{
    close_file();
    if (D.part[0] && DeleteFileA(D.part))
        log_line("download %lu: partial file deleted", (unsigned long)D.id);
    D.part[0] = 0;
}

/* Kept after a failure; an empty one is deleted (nothing to keep). */
static void keep_part(const char *why)
{
    close_file();
    if (!D.part[0])
        return;
    if (D.written == 0) {
        delete_part();
        sww_status("Download of %s failed: %s.", D.name, why);
        fin("%s.", why);
        return;
    }
    sww_status("Download of %s failed: %s. The %lu bytes received are kept in %s.", D.name, why,
               D.written, D.part);
    fin("%s. The %lu bytes received are kept in %s.", why, D.written, base(D.part));
    log_line("download %lu: failed (%s); %lu bytes kept in the partial file", (unsigned long)D.id, why,
             D.written);
}

/* COMPLETE: the partial file becomes the destination. MoveFileEx and
   ReplaceFile do not exist on Windows 95 and 98: an existing destination
   (confirmed by the user) is moved aside first, and deleted only once the
   new file is in place; a failed step is undone. */
static void complete(void)
{
    int k;
    close_file();
    if (!exists(D.dest)) {
        if (MoveFileA(D.part, D.dest)) {
            sww_status("Downloaded %s: %lu bytes.", D.dest, D.written);
            fin("");
            log_line("download %lu: complete, %lu bytes, moved into place", (unsigned long)D.id, D.written);
            D.part[0] = 0;
            return;
        }
        sww_status("Downloaded %lu bytes, but they could not be moved to %s: they are in %s.",
                   D.written, D.dest, D.part);
        fin("The file could not be moved into place; the %lu bytes are in %s.", D.written, base(D.part));
        log_line("download %lu: complete, MoveFile failed (%lu); kept in the partial file",
                 (unsigned long)D.id, (unsigned long)GetLastError());
        return;
    }
    if (!D.dest_existed) {
        sww_status("Downloaded %lu bytes, but a file appeared at %s meanwhile and is not replaced: they are in %s.",
                   D.written, D.dest, D.part);
        fin("A file appeared at the destination meanwhile and was not replaced; the bytes are in %s.",
            base(D.part));
        log_line("download %lu: complete; the destination appeared meanwhile, not replaced", (unsigned long)D.id);
        return;
    }
    for (k = 0; k < 99; k++) {
        if (!with_suffix(D.old, D.dest, ".old", k))
            break;
        if (MoveFileA(D.dest, D.old))
            break;
        if (!exists(D.old)) {
            k = 99;      /* the destination cannot be moved (in use, read-only) */
            break;
        }
    }
    if (k >= 99 || !D.old[0] || exists(D.dest)) {
        sww_status("Downloaded %lu bytes, but %s could not be replaced: they are in %s.", D.written, D.dest, D.part);
        fin("The existing file could not be replaced; the bytes are in %s.", base(D.part));
        log_line("download %lu: complete; the old destination could not be moved aside", (unsigned long)D.id);
        return;
    }
    if (!MoveFileA(D.part, D.dest)) {
        int back = MoveFileA(D.old, D.dest);
        sww_status("Downloaded %lu bytes, but %s could not be replaced: they are in %s%s%s.", D.written,
                   D.dest, D.part, back ? "" : "; the old file is in ", back ? "" : D.old);
        fin("The existing file could not be replaced; the bytes are in %s%s%s.", base(D.part),
            back ? "" : "; the old file is ", back ? "" : base(D.old));
        log_line("download %lu: complete; MoveFile into place failed, old file %s", (unsigned long)D.id,
                 back ? "restored" : "left aside");
        return;
    }
    D.part[0] = 0;
    if (DeleteFileA(D.old)) {
        sww_status("Downloaded %s: %lu bytes (the old file was replaced).", D.dest, D.written);
        fin("The old file was replaced.");
        log_line("download %lu: complete, %lu bytes, replaced the old file", (unsigned long)D.id, D.written);
    } else {
        sww_status("Downloaded %s: %lu bytes; the old file could not be deleted: it is %s.", D.dest, D.written, D.old);
        fin("The old file could not be deleted: it is %s.", base(D.old));
        log_line("download %lu: complete; the old file could not be deleted", (unsigned long)D.id);
    }
}

/* ------------------------------------------------------------- events */

void dl_offer(const sw_msg_download_offer *m)
{
    sw_u32 i, n;
    close_file();
    memset(&D, 0, sizeof(D));
    D.phase = P_OFFERED;
    D.serial = G.session_serial;
    D.id = m->download_id;
    D.size_known = (m->flags & SW_DL_SIZE_KNOWN) != 0;
    D.size = m->size.lo;
    dl_clean_name(m->filename.p, m->filename.n, GetACP() == 1252 && G.charset_ok, D.name);
    lstrcpyA(suggested, D.name);
    n = m->url.n < 200 ? m->url.n : 200;
    for (i = 0; i < n; i++)
        D.url[i] = (char)(m->url.p[i] < 0x20 || m->url.p[i] > 0x7E ? '?' : m->url.p[i]);
    D.url[n] = 0;
    log_line("download %lu offered: \"%s\", %s%lu bytes, from %s", (unsigned long)D.id, D.name,
             D.size_known ? "" : "size unknown, ", D.size_known ? D.size : 0UL, D.url);
    /* a navigation answered with a file: no document follows, and the
       address shown is the shown document's again (10.7) */
    if (G.loading) {
        G.loading = 0;
        sww_set_address(G.url);
        sww_nav_buttons();
    }
    if (D.size_known && m->size.hi) {
        /* 4 GiB or more: this client's limit, declined without a dialog */
        sww_status("The server offers %s, which is 4 GiB or larger: declined (this client stores less).", D.name);
        D.phase = P_CANCELLING;
        send_cancel(SW_DL_REASON_TOO_LARGE);
        return;
    }
    if (D.size_known)
        sww_status("The server offers %s (%lu bytes) from %s.", D.name, D.size, D.url);
    else
        sww_status("The server offers %s (size unknown) from %s.", D.name, D.url);
    show(1);
    PostMessageA(G.frame, WM_APP_DLOFFER, 0, 0);
}

/* OPENFILENAMEA as Windows 95 knows it: 76 bytes (checked when compiling) */
#define OFN_SIZE_95 (offsetof(OPENFILENAMEA, lpTemplateName) + sizeof(LPCSTR))
typedef char ofn_size_is_95[OFN_SIZE_95 == 76 ? 1 : -1];

typedef BOOL (WINAPI *save_fn)(LPOPENFILENAMEA);
static HINSTANCE cd_dll;
static save_fn cd_save;

/* The Save dialog (COMDLG32, loaded when first needed): 1 chosen, 0
   cancelled, -1 not available. Its message loop goes on dispatching the
   socket's events, so documents and keepalive continue meanwhile. */
static int save_dialog(char *path)
{
    OPENFILENAMEA o;
    char title[DL_NAME_MAX + 32];
    if (!cd_dll) {
        cd_dll = LoadLibraryA("COMDLG32.DLL");
        if (cd_dll)
            *(FARPROC *)&cd_save = GetProcAddress(cd_dll, "GetSaveFileNameA");
    }
    if (!cd_save)
        return -1;
    lstrcpyA(path, D.name);
    lstrcpyA(title, "Save download: ");
    lstrcatA(title, D.name);
    memset(&o, 0, sizeof(o));
    /* the Windows 95 structure: later fields are not given */
    o.lStructSize = (DWORD)OFN_SIZE_95;
    o.hwndOwner = G.frame;
    o.lpstrFilter = "All files (*.*)\0*.*\0";
    o.nFilterIndex = 1;
    o.lpstrFile = path;
    o.nMaxFile = MAX_PATH;
    o.lpstrTitle = title;
    o.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOREADONLYRETURN
              | OFN_NOCHANGEDIR | OFN_EXPLORER;
    return cd_save(&o) ? 1 : 0;
}

/* WM_APP_DLOFFER: the user's choice for the open offer. */
void dl_choose(void)
{
    char path[MAX_PATH];
    unsigned long serial = D.serial;
    sw_u32 id = D.id;
    int r;
    if (D.phase != P_OFFERED || D.dialog || D.owe_accept)
        return;
    r = G.test ? test_dl_choice(path) : 2;
    if (r == -1)
        return;                     /* test: no answer, the offer stays open */
    if (r == 2) {                   /* the dialog (test mode: answered by a timer) */
        D.dialog = 1;
        r = save_dialog(path);
        D.dialog = 0;
        log_line("download %lu: Save dialog %s", (unsigned long)id, r > 0 ? "answered" : r == 0 ? "cancelled"
                 : "not available");
    }
    /* the offer may have ended while the dialog was open */
    if (D.phase != P_OFFERED || D.id != id || serial != G.session_serial || !session_ok()
        || G.s->dec.dl.state != SW_DLS_OFFERED || G.s->dec.dl.id != id)
        return;
    if (r <= 0) {
        sww_status(r < 0 ? "The Save dialog is not available (COMDLG32.DLL): the download of %s is declined."
                         : "The download of %s is declined.", D.name);
        D.phase = P_CANCELLING;
        send_cancel(SW_DL_REJECTED);
        show(1);
        return;
    }
    lstrcpyA(D.dest, path);
    D.dest_existed = exists(D.dest);
    if (!create_part()) {
        sww_status("The download of %s cannot be saved next to %s: the partial file could not be created.",
                   D.name, D.dest);
        D.part[0] = 0;
        D.phase = P_CANCELLING;
        send_cancel(SW_DL_WRITE_FAILED);
        show(1);
        return;
    }
    log_line("download %lu: saving to the chosen destination%s", (unsigned long)D.id,
             D.dest_existed ? " (replacing a file)" : "");
    sww_status("Downloading %s to %s ...", D.name, D.dest);
    D.phase = P_ACTIVE;
    fin_text[0] = 0;
    dlw_open(D.name, D.dest, D.url);
    send_accept();
    show(1);
}

/* SW_EV_DOWNLOAD_CHUNK: bytes of the current DOWNLOAD_DATA, in the input. */
void dl_chunk(const sw_u8 *p, sw_u32 n)
{
    DWORD put = 0;
    if (D.phase != P_ACTIVE || !D.file || !n)
        return;                     /* cancelling: checked, then discarded */
    if (G.test && test_dl_fail_due(D.written, n)) {
        put = 0;                    /* a simulated write failure (test mode) */
    } else if (!WriteFile(D.file, p, n, &put, NULL)) {
        put = 0;
    }
    if (put != n) {
        D.write_failed = 1;
        D.written += put;
        D.phase = P_CANCELLING;
        send_cancel(SW_DL_WRITE_FAILED);
        keep_part("the file could not be written (is the disk full?)");
        show(1);
        return;
    }
    D.written += n;
    D.uncredited += n;
    grant();
    if (G.test && test_dl_cancel_due(D.written))
        dl_cancel_user();
    show(0);
}

void dl_end(const sw_msg_download_end *m)
{
    char msg[SW_DL_MESSAGE_MAX + 1];
    int outcome;
    sw_u32 i, n = m->message.n < SW_DL_MESSAGE_MAX ? m->message.n : SW_DL_MESSAGE_MAX;
    for (i = 0; i < n; i++)
        msg[i] = (char)(m->message.p[i] < 0x20 || m->message.p[i] > 0x7E ? '?' : m->message.p[i]);
    msg[n] = 0;
    log_line("download %lu: DOWNLOAD_END status %u, total %lu, client state %u%s%s", (unsigned long)m->download_id,
             (unsigned)m->status, (unsigned long)m->total.lo, (unsigned)m->state, n ? ": " : "", msg);
    if (D.phase == P_NONE || D.id != m->download_id)
        return;
    outcome = DLW_FAILED;
    if (m->state == SW_DLS_OFFERED) {
        /* withdrawn before an answer reached the server (expired, failed):
           an open dialog's choice is then ignored */
        delete_part();
        sww_status("The server withdrew the offer of %s%s%s.", D.name, n ? ": " : "", msg);
    } else if (m->state == SW_DLS_CANCELLING) {
        /* declined, or failed to write: the status already says so */
        if (D.user_cancel) {
            sww_status("The download of %s was cancelled; its partial file was deleted.", D.name);
            outcome = DLW_CANCELLED;
        }
    } else if (m->status == SW_DL_COMPLETE) {
        complete();
        outcome = D.part[0] ? DLW_NOT_IN_PLACE : DLW_COMPLETE;
    } else {
        char why[SW_DL_MESSAGE_MAX + 64];
        wsprintfA(why, "the server ended it (%s%s%s)",
                  m->status == SW_DL_TOO_LARGE ? "larger than 4 GiB" : m->status == SW_DL_CANCELLED ? "cancelled"
                  : "failed", n ? ": " : "", msg);
        keep_part(why);
    }
    done(outcome);
}

/* The connection closed: the transfer failed (no resume). */
void dl_closed(void)
{
    if (D.phase == P_NONE)
        return;
    if (D.phase == P_ACTIVE) {
        keep_part("the connection was lost");
        if (D.written)
            wsprintfA(lost, "The download of %s failed; the %lu bytes received are kept in %s.", D.name,
                      D.written, D.part);
        else
            wsprintfA(lost, "The download of %s failed.", D.name);
    } else if (D.phase == P_OFFERED) {
        delete_part();
        wsprintfA(lost, "The offer of %s ended with it.", D.name);
    }
    close_file();
    log_line("download %lu: ended by the closed connection", (unsigned long)D.id);
    if (D.phase == P_ACTIVE || D.phase == P_CANCELLING) {
        dlw_progress(D.written, D.size_known, D.size, "");
        dlw_final(D.user_cancel ? DLW_CANCELLED : DLW_FAILED,
                  D.user_cancel ? "The partial file was deleted; the connection then closed."
                  : fin_text[0] ? fin_text : "The connection was lost.");
    }
    D.phase = P_NONE;
    D.owe_accept = D.owe_cancel = 0;
}

/* The Cancel button: only the partial file this download created is deleted. */
void dl_cancel_user(void)
{
    if (D.phase != P_ACTIVE)
        return;
    D.user_cancel = 1;
    D.phase = P_CANCELLING;
    send_cancel(SW_DL_USER);
    delete_part();
    sww_status("Cancelling the download of %s ...", D.name);
    show(1);
}

void dl_shutdown(void)
{
    dl_closed();
    dlw_shutdown();
    if (cd_dll)
        FreeLibrary(cd_dll);
    cd_dll = 0;
    cd_save = 0;
}
