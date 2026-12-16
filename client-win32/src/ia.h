/* Splitweb Win32 client: the interaction state of one session (PROTOCOL.md
 * 10.3, 10.10, 10.11, 10.14; feature 13), portable C89 without Win32 calls
 * (tests/test_ia.c). interact.c shows it to the user and sends what it says.
 *
 * - At most one interaction is outstanding, from its CLICK or INPUT_TEXT
 *   until its INTERACTION_RESULT; seq starts at 1 and increases; after
 *   0xFFFFFFFF none is sent in the session.
 * - One text entry at a time keeps its own copy of the field: value,
 *   revision, target_node and flags. Open, it is shown in the dialog;
 *   confirmed, it waits for the outstanding result and is then sent.
 * - Documents act on the entry: another page load drops it; a SAME_PAGE
 *   document drops it when the field is gone or is a password field, takes
 *   the new revision when the field is unchanged, and otherwise takes the new
 *   value and flags and asks the user to confirm again.
 *
 * Nothing here records the value or the entered text anywhere. */
#ifndef IA_H
#define IA_H

#include "splitweb.h"

#define IA_CLICK 1
#define IA_TEXT  2

#define IA_ENTRY_NONE    0
#define IA_ENTRY_OPEN    1     /* shown to the user */
#define IA_ENTRY_WAITING 2     /* confirmed; waits for the outstanding result */

/* ia_begin, ia_open, ia_confirm */
#define IA_OK          0
#define IA_OFF         1       /* INTERACTION is not enabled */
#define IA_BUSY        2       /* an interaction is outstanding */
#define IA_EXHAUSTED   3       /* seq 0xFFFFFFFF was used */
#define IA_PASSWORD    4       /* a password field: no entry */
#define IA_NOT_TEXT    5       /* not a TEXT_INPUT region with TEXT_ENTRY */
#define IA_NO_MEMORY   6       /* no entry buffers */
#define IA_ENTRY_BUSY  7       /* another entry is open or waiting */
#define IA_WAIT        8       /* ia_confirm: confirmed, waits for the result */
#define IA_BAD_TEXT    9       /* ia_confirm: ia_text_problem says why */
#define IA_NO_ENTRY   10       /* ia_confirm: no open entry */

/* ia_result: 0, or why the result is a PROTOCOL_VIOLATION (10.11, checked by
   the client only) */
#define IA_R_NONE_OUTSTANDING 1
#define IA_R_SEQ              2
#define IA_R_NOT_SUBMITTED    3

/* ia_doc_begin, ia_doc_end, ia_closed: what happened to the entry */
#define IA_E_UNTOUCHED 0       /* no entry, or nothing to do */
#define IA_E_DROPPED   1       /* dropped without sending */
#define IA_E_KEPT      2       /* the field is unchanged: the new revision */
#define IA_E_CHANGED   3       /* new value and flags: confirm again */

typedef struct ia_entry {
    sw_u8 state;               /* IA_ENTRY_* */
    sw_u8 changed;             /* the field changed: shown with a notice */
    sw_u8 submit;              /* confirmed with SUBMIT */
    sw_u8 pad;
    sw_u16 flags;              /* the region's flags (SW_RF_*) */
    sw_u16 value_len, text_len;
    sw_u32 revision, target;
    sw_u8 value[SW_INPUT_TEXT_MAX];   /* the field's value, as the region gave it */
    sw_u8 text[SW_INPUT_TEXT_MAX];    /* the confirmed text */
} ia_entry;

/* The entry's buffers, one heap block allocated when a session enables
   INTERACTION (interact.c): its copy, the dialog's text, and the conversions
   between the ANSI code page and windows-1252 (wide: UTF-16 code units). */
#define IA_EDIT_MAX 2048        /* the EDIT control's limit in the ANSI code page */
typedef struct ia_buffers {
    ia_entry e;
    char edit[IA_EDIT_MAX + 1];
    sw_u16 wide[IA_EDIT_MAX + 1];
    char conv[IA_EDIT_MAX + 1];
} ia_buffers;
/* the dialog's own resources: its windows, the EDIT control's text and undo
   buffers; an allowance, not a measurement */
#define IA_DIALOG_ALLOWANCE (8UL * 1024UL)
/* The fixed amount counted in the overhead O before the budgets are chosen
   whenever INTERACTION is offered (10.14). */
unsigned long ia_fixed_bytes(void);

typedef struct ia_state {
    int on;                    /* INTERACTION is enabled in the session */
    int busy;                  /* an interaction is outstanding */
    int exhausted;             /* seq 0xFFFFFFFF was used */
    sw_u32 next_seq;
    sw_u32 out_seq;            /* the outstanding interaction */
    sw_u8 out_kind;            /* IA_CLICK or IA_TEXT */
    sw_u8 out_submit;          /* its INPUT_TEXT has SUBMIT */
    sw_u8 dropped_why;         /* the last drop: IA_WHY_* */
    sw_u8 pad;
    ia_entry *e;               /* the entry's buffers, NULL if none */
} ia_state;

#define IA_WHY_LOAD    1       /* another page load began */
#define IA_WHY_GONE    2       /* the field is no longer on the page */
#define IA_WHY_PASS    3       /* the field became a password field */
#define IA_WHY_CLOSED  4       /* the connection closed */
#define IA_WHY_NAV     5       /* the user requested a navigation or STOP */

/* A new session. E: the entry buffers (or NULL: no text entry). */
void ia_start(ia_state *s, int on, ia_entry *e);

/* A CLICK or INPUT_TEXT is about to be sent: its seq, and the interaction is
   outstanding. IA_OK, IA_OFF, IA_BUSY or IA_EXHAUSTED. */
int ia_begin(ia_state *s, int kind, int submit, sw_u32 *seq);
/* The message just begun could not be encoded: nothing is outstanding. */
void ia_unsend(ia_state *s);

/* INTERACTION_RESULT: 0 (the interaction ended), or IA_R_*. */
int ia_result(ia_state *s, const sw_msg_result *r);

/* A TEXT_ENTRY region: opens the entry on a copy of it. G: the region's body,
   TEXT its bytes, REVISION the document's. IA_OK, IA_OFF, IA_NOT_TEXT,
   IA_PASSWORD, IA_NO_MEMORY or IA_ENTRY_BUSY. */
int ia_open(ia_state *s, const sw_rec_region *g, const sw_u8 *text, sw_u32 revision);

/* The user confirmed TEXT (windows-1252, as INPUT_TEXT sends it) with the
   entry as shown, SUBMIT for "send and submit". IA_OK: send it now
   (ia_take); IA_WAIT: it waits for the outstanding result; IA_BAD_TEXT: not
   valid for this field (nothing changes), also SUBMIT of a text with a line
   break in a multi-line field; IA_NO_ENTRY. SUBMIT is allowed for a
   multi-line field when the text has no line break (D-200). */
int ia_confirm(ia_state *s, const sw_u8 *text, sw_u32 n, int submit);
/* 1 when the text (windows-1252) contains a CR or LF. */
int ia_has_line_break(const sw_u8 *text, sw_u32 n);
/* The user cancelled the open entry. */
void ia_cancel(ia_state *s);
/* A confirmed entry and nothing outstanding: begins its INPUT_TEXT (seq,
   revision, target, flags; the text stays in s->e->text until the next
   entry) and returns 1. 0 if there is none to send now. */
int ia_take(ia_state *s, sw_u32 *seq, sw_u32 *revision, sw_u32 *target, sw_u8 *flags);

/* BEGIN_DOCUMENT: another page load drops the entry. */
int ia_doc_begin(ia_state *s, int same_page);
/* END_DOCUMENT of D: a SAME_PAGE document decides about the entry. */
int ia_doc_end(ia_state *s, const sw_doc *d, int same_page);
/* The connection closed: nothing outstanding, the entry dropped. */
int ia_closed(ia_state *s);
/* A confirmed entry that still waits is dropped (WHY); an open one stays. */
int ia_drop_waiting(ia_state *s, int why);

/* Why TEXT cannot be sent in a field (MULTILINE or not), as a message for
   the user, or NULL when it can: windows-1252 (PROTOCOL.md 3.1, 10.10),
   at most 1024 bytes, line breaks only as CR LF and only when multi-line. */
const char *ia_text_problem(const sw_u8 *text, sw_u32 n, int multiline);

/* The status-strip text of a region under the pointer, never a field's value.
   Returns IA_D_ACT (the region can be acted on: the link cursor), IA_D_INFO
   (shown, not acted on) or IA_D_NONE (nothing to show). LINK shows its URL.
   OUT holds CAP bytes. */
#define IA_D_NONE 0
#define IA_D_ACT  1
#define IA_D_INFO 2
int ia_describe(const sw_rec_region *g, const sw_u8 *text, char *out, unsigned cap);

#endif
