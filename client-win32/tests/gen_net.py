"""Network-mode test files for the Win32 client (2.5c phase B, D-086; protocol 0.4, C2g g4).

Usage: python3 gen_net.py OUTDIR [--server ADDRESS] [--port 8091] [--old-version 0.5]

Writes, next to the fixtures of gen_scenes.py:
- NET.INI   [network] transport=plaintext, the server's address and port;
- NETR.INI  the same address, a port where nothing listens (connection refused or
            unanswered);
- NETX.INI  a transport this version does not have (refused, no fallback);
- N1.TXT    connection, negotiation, the synthetic page, address bar, links (CLICK),
            BACK, RESIZE, a server ERROR, keepalive, a connection closed inside a
            document, disconnection and reconnection, resource release;
- NS.TXT    the rendering scenes over the network: shots with the probes of
            NPROBES.JSN, and compares; with the coverage masks (S10) and the image
            codecs and placeholders (S11) of protocol 0.4;
- NI.TXT    images over protocol 0.4 (C2g g4), one script for several image budgets:
            run with NET.INI (the automatic profile; also with -m 2, 4 or 8) and with
            NIR.INI (RAW only), NID.INI (DEFLATE only), NIZ.INI (no image budget) and
            NIT.INI (a small budget: cache pressure, CACHE_FULL and TOO_LARGE). Photograph
            pages (JPEG candidates) and a page sharing one of their images (reuse across
            documents, frees before BEGIN_DOCUMENT), Back to the first (the previous
            document's images), 40 small images (pressure), an image wider than JPEG
            allows, the codecs and masks scenes, a workload, an image the client cannot
            decode (its DECODE_FAILED report, then the server's DECODING_FAILED
            placeholder), forced memory failures (imgfail: DECODE_NO_MEMORY reports),
            reports queued while disconnected and a reconnection (D-136 R1: the log says
            "image reports not sent"), and disconnection and reconnection cycles; imgstat
            after each step. tests/replay_net.py replays the same navigation against
            the synthetic server with each profile's HELLO, on the host;
- D1.TXT    the D1 baseline workload against the browsing server and its test pages
            d1a.html and d1b.html, with perf summaries and decoded-copy CRCs (see
            d1_scripts); D1T.TXT the same pages with D1T.INI (a small image budget:
            placeholders, forced copy failures and the client's reports);
- NW.TXT    the 2.5b workloads, with memory and timing (run with -m 2, 4 or 8);
- NE.TXT    no server: run with -i NETR.INI;
- NX.TXT    no transport: run with -i NETX.INI (nothing is sent, no fallback);
- NB.TXT    SERVER_BUSY: against a server started with --max-sessions 0;
- NC.TXT    the navigation controls: Back, Forward, Reload and Stop, their
            buttons, an ignored FORWARD, STOP and RELOAD during a slow load;
- ND.TXT    downloads: complete (size known and unknown), declined,
            suggested names, cancelled by the user, failed on the server, a simulated
            write failure, replacing a file, a partial name already taken, 4 GiB,
            an expired offer, a download across documents, the real Save dialog, a
            lost connection;
- NL.TXT    one 100 000 000-byte download, with memory before and after; the file is
            checked, then deleted;
- N01.TXT   the protocol version on hardware (D-114), one short run with NETV.INI: a server of
            another 0.x version (--old-port, tools/synthetic/other_version.py
            --old-version, default 0.5) refuses
            the client twice with its reason; a build of the 1.x series (--legacy-port)
            is tried once, its outcome logged, not asserted (it closes without draining);
            the Settings move the client to the server of this version (--port), which
            accepts it;
            a document, an image page, Back, Forward, Reload, Stop during a slow load,
            the image page again (the server reuses the cached images), memory and GDI
            accounting; no screenshots, no downloads;
- NF.TXT    the scroll position (protocol 0.2, D-115), one short run with NET.INI: a page
            opened at a fragment (INITIAL), links to other fragments of it, to a missing
            target and to the end (clamped), Back and Forward between fragments, a typed
            fragment, RELOAD and another page and back (a new document at the fragment);
            the number of documents shows that fragments send none; no screenshots;
- NK.TXT    the Connection settings dialog and connection errors (run with NET.INI;
            servers on --port P and P+1, a program that is not a Splitweb server on
            P+2, nothing on 8099): invalid values, another port, refused, not a
            Splitweb server, no answer (192.0.2.1, a documentation address), a name
            that does not resolve, correction without restarting, a change during a
            download, local fixture mode and back; it ends on port P+1;
- NP.TXT    the download progress window: a completed download and its final state,
            rate and time left, closing while running (kept), the browser used
            meanwhile, Cancel in the window, a size not announced (no percentage), a
            failure on the server, a long destination, closing when complete, the
            window's layout, and its screenshots when the display can be read back;
- NH.TXT    the link cursor (D-095): the hand and the link in the status strip over a
            link, the arrow and the status text elsewhere, brought up to date without
            moving the pointer after scrolling, after a new document and after a
            resize; the pointer outside the viewport;
- NH2.TXT   NH with the built-in hand, the fallback for Windows 95 (which has no
            system hand), forced where the system has one;
- NK2.TXT   a new start with the INI file NK saved (collect it): the settings persist.
- NT.TXT    checkpoint B, against the browsing server and its test origin (as NR): the
            window title follows the shown document through navigation, an empty
            document title (its URL), redirects (the effective URL), the site's error
            page, the server's error page, Back, Forward and Reload, and never keeps
            the previous page's address; the "Unencrypted connection" indicator stays
            while status messages change, and goes in local fixture mode (the
            Settings step rewrites the INI file of the job's directory);
- NR.TXT    milestone 2 phase 1, against the browsing server (server/browse.py): the
            local test pages of server/tests/pages on the server's test origin
            (--pages, default 127.0.0.1:8097, as seen from the server), then Hacker News
            and the Wikipedia article on the Intel 80486 (internet access needed on the
            server), a resize, with memory, paint and scrolling times and shots.

The server's address is given at generation time (default 127.0.0.1) and is written
only into these generated files, never into the repository. N1 expects a server
started with --ping-interval 2.
"""
import argparse
import importlib.util
import json
import sys
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import gen_scenes as GS  # noqa: E402


def synthetic_crc(n):
    """CRC-32 of the first n bytes of a synthetic download (tools/synthetic/check.py)."""
    path = Path(__file__).resolve().parents[2] / "tools" / "synthetic" / "check.py"
    spec = importlib.util.spec_from_file_location("synthetic_check", path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    crc, off = 0, 0
    while off < n:
        k = min(1 << 16, n - off)
        crc = zlib.crc32(mod.content(off, k), crc)
        off += k
    return f"{crc:08x}"


def wait_after_go(script, sec=30):
    """A scene script of gen_scenes for the network: each go is followed by a wait;
    horizontal panning, clicks and stepping are left out (a document wider than the
    viewport is clamped by the server, and a click would navigate)."""
    out, panned = [], False
    for line in script:
        cmd = line.split()[0]
        if cmd == "pan":
            panned = line != "pan 0"
            continue
        if panned or cmd in ("click", "next"):
            continue
        out.append(line)
        if cmd == "go":
            out.append(f"wait {sec}")
    return out


# [images] of the NI profiles (IMAGES.md 4.6; each value only lowers the computed one). The
# same overrides are dumped by tests/hello_dump.c (H32_16<tag>.BIN) for tests/replay_net.py.
NI_INI = {
    "NIR.INI": ["Codecs="],
    "NID.INI": ["Codecs=deflate"],
    "NIZ.INI": ["ImageBudgetKiB=0"],
    "NIT.INI": ["ImageBudgetKiB=160", "DecodeReserveKiB=40", "MaxEncodedKiB=48", "MaxDecodedKiB=128"],
}


# D1T.INI: the D1 constrained profile (the NIT values): the 600 x 450 photographs are
# TOO_LARGE, so the server sends placeholders.
D1T_INI = NI_INI["NIT.INI"]


def d1_scripts(vw, vh, pages):
    """D1.TXT and D1T.TXT (docs/d/D1-BASELINE.md): the D1 workload against the browsing server
    (server/browse.py) and the test pages d1a.html and d1b.html of its test origin. The
    client logs its perf summaries and the CRC of every decoded copy (perf crc on);
    tests/d1_verify.py compares them with the recording of tests/d1_proxy.py. No shots.
    D1 (NET.INI): navigation, scrolling to the JPEG photographs, repaints, reuse across
    documents, Back, disconnection and a new session. D1T (D1T.INI): server placeholders
    (TOO_LARGE), forced copy failures (local placeholders and the client's DECODE_NO_MEMORY
    reports), Reload, a new session."""
    a, b = f"http://{pages}/d1a.html", f"http://{pages}/d1b.html"
    head = ["info", f"size {vw} {vh}", "perf crc on", "mem start", "netstate idle", "imgstat start"]
    tail = ["netstats", "perf end", "disconnect", "netstate idle", "mem end", "quit"]
    d1 = head + [
        f"go {a}", "wait 60", "netstate ready", f"address {a}", "paint 3", "imgstat d1a", "perf d1a",
        "scrollby 1300", "paint 1", "scrolltime 10 -100", "scroll 0", "paint 1", "imgstat d1a-scrolled",
        f"go {b}", "wait 60", f"address {b}", "paint 1", "scrollby 900", "paint 1", "scroll 0",
        "imgstat d1b",
        "back", "wait 60", f"address {a}", "paint 1", "scrollby 1300", "paint 1", "scroll 0", "imgstat back",
        "perf navigation", "mem before-reconnect",
        "disconnect", "netstate idle", f"go {b}", "wait 60", "netstate ready", "paint 1", "scrollby 900",
        "paint 1", "imgstat reconnected"] + tail
    d1t = head + [
        f"go {a}", "wait 60", "netstate ready", "paint 1", "scrollby 1300", "paint 1", "scroll 0",
        "imgstat d1a",
        "imgfail 2", "reload", "wait 60", "paint 1", "imgstat nomem",
        "reload", "wait 60", "paint 1", "imgstat nomem-reload",
        "disconnect", "netstate idle", f"go {b}", "wait 60", "netstate ready", "paint 1", "scrollby 900",
        "paint 1", "imgstat d1b"] + tail
    return d1, d1t


def ni_script(vw, vh):
    """NI.TXT: images over protocol 0.4 (see the module docstring). Only what holds for every
    profile is asserted; the placeholders, codecs and reports are in the log (imgstat,
    "placeholder server:", "report") and, for the server's side, checked on the host by
    replay_net.py."""
    t = "http://test.invalid"
    ni = ["info", f"size {vw} {vh}", "mem start", "netstate idle", "imgstat start",
          # photographs, then a page sharing one of them, then Back
          "type test.invalid/photos", "wait 60", "netstate ready", f"address {t}/photos", "paint 3",
          "imgstat photos", "scrollby 400", "paint 1", "imgstat photos-scrolled", "scroll 0",
          f"go {t}/photos2", "wait 60", f"address {t}/photos2", "paint 1", "imgstat photos2",
          "back", "wait 60", f"address {t}/photos", "paint 1", "imgstat back",
          # pressure: 40 small images; an image wider than JPEG allows
          f"go {t}/many", "wait 60", f"address {t}/many", "paint 1", "imgstat many",
          f"go {t}/wide", "wait 60", f"address {t}/wide", "paint 1", "imgstat wide",
          # the codecs and placeholders scene, the masks scene, a workload
          "go http://scene.invalid/codecs", "wait 60", "paint 1", "compare", "imgstat codecs",
          "go http://scene.invalid/masks", "wait 60", "paint 1", "compare", "imgstat masks",
          "go http://workload.invalid/wikipedia", "wait 120", "paint 1", "scrolltime 5 300", "scroll 0",
          "imgstat workload",
          # a decoding failure: reported, not fatal; the server then sends DECODING_FAILED
          f"go {t}/corrupt", "wait 60", f"address {t}/corrupt", "paint 1", "expect ok", "imgstat corrupt",
          "reload", "wait 60", "paint 1", "expect ok", "imgstat corrupt-reload",
          # forced memory failures: DECODE_NO_MEMORY reports, once per image and revision
          "imgfail 2", f"go {t}/photos", "wait 60", "paint 1", "imgstat nomem",
          "reload", "wait 60", "paint 1", "imgstat nomem-reload",
          # reports queued without a connection, then a new session (D-136 R1)
          "disconnect", "netstate idle", "imgfail 3", "scrollby 400", "paint 1", "imgstat queued",
          f"go {t}/photos2", "wait 60", "netstate ready", f"address {t}/photos2", "paint 1",
          "imgstat reconnected",
          # session lifecycle: disconnection and reconnection, memory back where it was
          "mem before-cycles"]
    for _ in range(3):
        ni += ["disconnect", "netstate idle", f"go {t}/photos", "wait 60", "netstate ready", "paint 1"]
    ni += ["mem after-cycles", "imgstat end", "netstats", "disconnect", "netstate idle", "mem end", "quit"]
    return ni


def nq_script(vw, vh, large=False):
    """The bounded physical smoke test (C2g plan §15, §16): one session, the photograph pages,
    reuse and Back, the codecs scene with compare, image and memory statistics, a normal end.
    large: NQ8, which adds test.invalid/photo-large, whose photograph a PAL8 session receives
    as JPEG (the others are DEFLATE there), for the 8-bpp run (docs/d/D-PLANNING-NOTES.md §2)."""
    s = ["info", f"size {vw} {vh}", "mem start", "netstate idle", "imgstat start",
         "type test.invalid/photos", "wait 60", "netstate ready", "address http://test.invalid/photos",
         "paint 3", "imgstat photos", "go http://test.invalid/photos2", "wait 60", "paint 1", "imgstat photos2",
         "back", "wait 60", "address http://test.invalid/photos", "paint 1", "imgstat back",
         "go http://scene.invalid/codecs", "wait 60", "paint 1", "compare", "imgstat codecs"]
    if large:
        s += ["go http://test.invalid/photo-large", "wait 60", "address http://test.invalid/photo-large",
              "paint 1", "compare", "paint 3", "imgstat photo-large"]
    return s + ["imgstat end", "netstats", "disconnect", "netstate idle", "mem end", "quit"]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out")
    ap.add_argument("--server", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=8091)
    ap.add_argument("--old-port", type=int, default=8095,
                    help="a server of another 0.x protocol version (other_version.py), for "
                         "N01.TXT (NETV.INI)")
    ap.add_argument("--old-version", default="0.5",
                    help="the version that server speaks (other_version.py's argument)")
    ap.add_argument("--legacy-port", type=int, default=8096,
                    help="a server of the 1.x series, for N01.TXT")
    ap.add_argument("--pages", default="127.0.0.1:8097",
                    help="the browsing server's test origin serving server/tests/pages (NR.TXT)")
    a = ap.parse_args()
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)

    def ini(name, transport, port):
        (out / name).write_text("\r\n".join([
            "[network]", f"transport={transport}", f"server={a.server}", f"port={port}", ""]))
    ini("NET.INI", "plaintext", a.port)
    ini("NETR.INI", "plaintext", 8099)
    ini("NETX.INI", "tls", a.port)
    ini("NETV.INI", "plaintext", a.old_port)
    for name, lines in list(NI_INI.items()) + [("D1T.INI", D1T_INI)]:
        ini(name, "plaintext", a.port)
        with open(out / name, "a", newline="") as f:
            f.write("\r\n".join(["[images]"] + lines + [""]))

    shots = GS.Shots()
    _, sc_r = GS.scene_rects(shots)
    _, sc_t = GS.scene_text(shots)
    _, sc_i = GS.scene_images(shots, "rgb555", "A")
    _, sc_l = GS.scene_layers(shots)
    _, sc_h = GS.scene_tall(shots)
    _, sc_k = GS.scene_codecs(shots)
    GS.scene_page()
    VW, VH = GS.VW, GS.VH

    def centre(label):
        x, y, w, h = GS.PAGE_LINKS[label]
        return f"click {int(x + w / 2)} {int(y + h / 2)}"

    page = "http://scene.invalid/page"
    n1 = ["info", f"size {VW} {VH}", "mem start", "shadow", "inputprobe on", "netstate idle",
          # connection and negotiation on the first address; typed without a scheme,
          # the address bar then shows the URL the server announces
          "type scene.invalid/page", "wait 30", "netstate ready",
          f"address {page}", f"status Done: {page}", "compare", "wshot NP0.BMP", "shot NP1.BMP",
          "scrollby 300", "compare", "scroll 0",
          # links: CLICK, the server follows them; BACK
          centre("Text"), "wait 30", "address http://scene.invalid/text", "compare",
          "back", "wait 30", f"address {page}", "compare",
          centre("Pictures"), "wait 30", "address http://scene.invalid/images-rgb555", "compare",
          "back", "wait 30", f"address {page}",
          # a query and a fragment are kept in the announced URL
          "type scene.invalid/page?q=1#top", "wait 30", f"address {page}?q=1#top",
          # an address the server has no page for: a non-fatal ERROR
          "type http://scene.invalid/nothing", "wait 30", "status Server error 4", "netstate ready",
          # RESIZE: the server sends the page again for the new viewport
          "go http://scene.invalid/rects", "wait 30", "size 500 360", "wait 30", "compare",
          f"size {VW} {VH}", "wait 30", "compare",
          # keepalive (server --ping-interval 2): idle for 7 s, still connected
          "sleep 7000", "netstate ready",
          # the connection closed inside a document: what was shown stays shown
          "go http://test.invalid/drop", "wait 30", "netstate idle", "status Disconnected",
          "compare",
          # reconnection: a new session
          "type scene.invalid/page", "wait 30", "netstate ready", f"address {page}", "compare",
          # disconnection by the client, then reconnection five times
          "mem before-cycles"]
    for _ in range(5):
        n1 += ["disconnect", "netstate idle", "go http://scene.invalid/images-rgb555", "wait 30",
               "netstate ready"]
    n1 += ["compare", "mem after-cycles", "netstats", "disconnect", "mem end", "quit"]

    ns = (["info", f"size {VW} {VH}", "mem start", "shadow"]
          + wait_after_go(sc_r) + wait_after_go(sc_t) + wait_after_go(sc_i)
          + wait_after_go(sc_l) + wait_after_go(sc_h) + wait_after_go(sc_k)
          + ["go http://scene.invalid/masks", "wait 30", "mask mark", "paint 1", "mask expect drawn",
             "compare", "mask verify", "scrollby 300", "compare", "mask verify", "scroll 0"]
          + ["go http://scene.invalid/page", "wait 30", "compare", "scrollby 37", "compare",
             "scrollby 300", "compare", "mem scenes", "netstats", "quit"])
    names = {l.split()[1][:-4] for l in ns if l.startswith("shot ")}
    nprobes = {k: v for k, v in shots.shots.items() if k in names}

    nw = ["info", f"size {VW} {VH}", "mem start", "shadow", "inputprobe on"]
    for k, site in enumerate(("wikipedia", "hn", "github", "g1", "discourse"), 1):
        nw += [f"go http://workload.invalid/{site}", "wait 120", f"mem doc{k}", "paint 3",
               "scrolltime 10 300", "scroll 0", "compare"]
    nw += ["back", "wait 120", "compare", "back", "wait 120", "compare", "mem end", "netstats",
           "wshot NW.BMP", "disconnect", "mem closed", "quit"]

    ne = ["info", f"size {VW} {VH}", "netstate idle", "type scene.invalid/page", "wait 40",
          "netstate idle", "status Cannot connect", "status Check that the Splitweb server is running",
          "mem end", "quit"]
    nx = ["info", f"size {VW} {VH}", "type scene.invalid/page", "status no fallback", "netstate idle",
          "mem end", "quit"]
    nb = ["info", f"size {VW} {VH}", "type scene.invalid/page", "wait 40", "netstate idle",
          "status the server is busy", "type scene.invalid/page", "wait 40",
          "netstate idle", "mem end", "quit"]

    rects, slow = "http://scene.invalid/rects", "http://test.invalid/slow"
    nc = ["info", f"size {VW} {VH}", "mem start", "shadow", "netstate idle", "buttons 0 0 0 0",
          "type scene.invalid/page", "wait 30", "netstate ready", f"address {page}", "buttons 1 1 1 0",
          f"go {rects}", "wait 30", f"address {rects}",
          "back", "wait 30", f"address {page}", "compare",
          "forward", "wait 30", f"address {rects}", "compare",
          "reload", "wait 30", f"address {rects}", f"status Done: {rects}", "compare",
          # no next entry: the server ignores FORWARD, nothing arrives
          "forward", "sleep 1500", "netstate ready", f"address {rects}",
          # STOP during a load (5 s): nothing follows, the shown document stays current
          f"go {slow}", "sleep 1000", "buttons 1 1 1 1", "stop", "buttons 1 1 1 0", "status Stopped.",
          f"address {rects}", "sleep 6000", f"address {rects}", "netstate ready", "compare",
          # RELOAD during a load: the load is abandoned, the last document comes again
          f"go {slow}", "sleep 1000", "reload", "wait 30", f"address {rects}", "sleep 6000",
          f"address {rects}", "compare",
          # a load that completes
          f"go {slow}", "wait 30", "status Done:", "buttons 1 1 1 0",
          "netstats", "disconnect", "buttons 0 0 0 0", "mem end", "quit"]

    # NH: the link cursor. Points in the 640x400 viewport of the synthetic page: a
    # sidebar link (572, 171, w, 20) -> /rects; plain text at (300, 300); the footer
    # link (18, 2128, w, 20) -> /page, at view y 354 once scrolled to the bottom
    # (2174 - 400 = 1774); the navigation bar's "Text" link (82.75, 66, 36.75, 26).
    def pause():
        return "sleep 300"
    nh = ["info", f"size {VW} {VH}", "mem start", "type scene.invalid/page", "wait 30", "netstate ready",
          "pointer 600 180", pause(), "cursor hand", "hovertext Link: http://scene.invalid/rects",
          "pointer 300 300", pause(), "cursor arrow", f"hovertext Done: {page}",
          "pointer 600 202", pause(), "cursor hand", "hovertext Link: http://scene.invalid/text",
          "pointer 300 300", pause(), "cursor arrow",
          # scrolling under a still pointer: the footer link comes under it, then leaves
          "pointer 40 362", pause(), "cursor arrow", f"hovertext Done: {page}",
          "scroll 1774", pause(), "cursor hand", f"hovertext Link: {page}",
          "scroll 0", pause(), "cursor arrow", f"hovertext Done: {page}",
          # a new document under a still pointer: the link it was over is gone, and
          # comes back with the page
          "pointer 100 79", pause(), "cursor hand", "hovertext Link: http://scene.invalid/text",
          "go http://scene.invalid/rects", "wait 30", pause(), "cursor arrow",
          "hovertext Done: http://scene.invalid/rects",
          "back", "wait 30", pause(), "cursor hand", "hovertext Link: http://scene.invalid/text",
          # a resize: the page is sent again, the link under the pointer still found
          "size 500 360", "wait 30", pause(), "cursor hand", "hovertext Link: http://scene.invalid/text",
          f"size {VW} {VH}", "wait 30", pause(), "cursor hand",
          # the pointer leaves the viewport (onto the address bar): the status text is back
          "pointer 300 -30", pause(), f"hovertext Done: {page}",
          "pointer 600 180", pause(), "cursor hand",
          "click 600 180", "wait 30", "address http://scene.invalid/rects", pause(), "cursor arrow",
          "netstats", "disconnect", "mem end", "quit"]

    dl = "http://download.invalid"

    def got(name, n):
        return f"fileinfo {name} {n} {synthetic_crc(n)}"

    nd = ["info", f"size {VW} {VH}", "mem start", "type scene.invalid/page", "wait 30", "netstate ready",
          "mem session",
          # complete, size known: saved under the chosen name, the page stays shown
          "dl save F1.BIN", f"go {dl}/size/100000", "wait 60", got("F1.BIN", 100000), "nofile F1.BIN.part",
          "status Downloaded", f"address {page}",
          # complete, size unknown
          "dl save F2.BIN", f"go {dl}/unknown/50000", "wait 60", got("F2.BIN", 50000),
          # declined
          "dl decline", f"go {dl}/size/5000", "wait 60", "status is declined",
          # the server's suggested names are cleaned for the Save dialog
          "dl decline", f"go {dl}/name/..%5Cevil%3A%22name%22.exe", "wait 60", "dlname _name_.exe",
          "dl decline", f"go {dl}/name/CON.txt", "wait 60", "dlname download.bin",
          # cancelled by the user: the partial file is deleted
          "dl save F3.BIN cancelat 20000", f"go {dl}/size/300000", "wait 60", "nofile F3.BIN",
          "nofile F3.BIN.part", "status was cancelled",
          # failed on the server: the partial file is kept
          "dl save F4.BIN", f"go {dl}/fail/3000", "wait 60", "nofile F4.BIN", got("F4.BIN.part", 3000),
          "status failed",
          # a write failure (simulated at byte 10000): the bytes written before are kept
          "dl save F5.BIN failat 10000", f"go {dl}/size/100000", "wait 60", "nofile F5.BIN",
          "exists F5.BIN.part", "status could not be written",
          # replacing an existing file, as confirmed in the Save dialog
          "dl save F1.BIN", f"go {dl}/size/2000", "wait 60", got("F1.BIN", 2000), "nofile F1.BIN.old",
          "nofile F1.BIN.part",
          # the partial name is taken (F4.BIN.part): the next one is used, the old one untouched
          "dl save F4.BIN", f"go {dl}/size/1000", "wait 60", got("F4.BIN", 1000), got("F4.BIN.part", 3000),
          "nofile F4.BIN.part2",
          # 4 GiB announced: declined without asking
          "dl save F6.BIN", f"go {dl}/huge", "wait 60", "nofile F6.BIN", "nofile F6.BIN.part", "status 4 GiB",
          # unanswered: the server's offer expires after 3 s
          "dl none", f"go {dl}/expire", "wait 30", "status withdrew",
          # a download across documents: a page is requested while it runs
          "dl save F7.BIN", f"go {dl}/size/3000000", f"go {rects}", "wait 120 2", got("F7.BIN", 3000000),
          f"address {rects}",
          # the real Save dialog, answered by the script
          "dl dialog F9.BIN", f"go {dl}/size/7000", "wait 60", got("F9.BIN", 7000),
          # the connection is lost during a download: the partial file is kept
          "mem downloads", "dl save F8.BIN", f"go {dl}/size/30000000", "sleep 400", "disconnect",
          "nofile F8.BIN", "exists F8.BIN.part", "status Disconnected", "status bytes received are kept",
          "netstate idle",
          "mem end", "netstats", "quit"]
    nl = ["info", f"size {VW} {VH}", "mem start", "type scene.invalid/page", "wait 30", "netstate ready",
          "mem before", "dl save BIG.BIN", f"go {dl}/100mb", "wait 900", "mem after",
          got("BIG.BIN", 100000000), "delete BIG.BIN", "nofile BIG.BIN.part", "netstats", "disconnect",
          "mem end", "quit"]

    # the download progress window (C1, C2): numbers, rate and time left, the source URL, a long
    # destination, close while running, Cancel, final states, closing when complete, layout, shots
    longname = "LONG-DESTINATION-NAME-XXXX.BIN"           # fits after "C:\\...\\run\\"
    verylong = "A" * 60 + "-long-destination-name-" + "B" * 40 + ".BIN"   # wider than the field
    np_ = ["info", f"size {VW} {VH}", "mem start", "type scene.invalid/page", "wait 30", "netstate ready",
           "dlwin none", "dlwin autoclose off",
           # complete, size known: the final state stays, Close closes the window
           "dl save P1.BIN", f"go {dl}/size/100000", "wait 60", got("P1.BIN", 100000),
           "dlwin Download complete: file-100000.bin|", "dlwin |http://download.invalid/size/100000|",
           "dlwin P1.BIN|", "dlwin 100 000 of 100 000 bytes (100%) in ", "dlwin Average transfer rate: ",
           "dlwin |Download complete.|", "dlwin Close|", "dlwin layout", "dlwin shot DLDONE.BMP",
           "dlwin press", "dlwin none",
           # running: rate and time left after 2 s; closing asks (test answer No: nothing changes);
           # the browser stays usable; the window's Cancel cancels and deletes the partial file
           "dl save P2.BIN", f"go {dl}/size/30000000", "sleep 2600", "dlwin running", "dlwin of 30 000 000 bytes",
           "dlwin % of file-30000000.bin|", "dlwin Transfer rate: ", "dlwin Time left: about ",
           "dlwin Downloading", "dlwin Cancel|", "dlwin layout", "dlwin shot DLRUN.BMP",
           "dlwin close no", "dlwin running",
           f"go {rects}", "wait 30", f"address {rects}", "dlwin running",
           "dlwin press", "wait 60", "nofile P2.BIN", "nofile P2.BIN.part",
           "dlwin Download cancelled: file-30000000.bin|", "dlwin Download cancelled. The partial file was deleted.",
           "dlwin Close|",
           # size not announced: no percentage, no time left; the close question answered Yes cancels
           "dl save P3.BIN", f"go {dl}/unknown/30000000", "sleep 1600", "dlwin size not announced",
           "dlwin Transfer rate: ", "dlwin close yes", "wait 60", "nofile P3.BIN.part", "dlwin Download cancelled.",
           # failed on the server: the partial file is kept, and the window says so
           "dl save P4.BIN", f"go {dl}/fail/3000", "wait 60", got("P4.BIN.part", 3000),
           "dlwin Download failed: broken.bin|", "dlwin Download failed. The server ended it (failed",
           "dlwin bytes received are kept in P4.BIN.part.|",
           "dlwin 3 000 of 6 000 bytes (50%) in ", "dlwin shot DLFAIL.BMP",
           # a long destination: the whole path is kept in the field, scrolled to its end (logged)
           f"dl save {longname}", f"go {dl}/size/5000", "wait 60", got(longname, 5000),
           f"dlwin \\{longname}|", "dlwin |C:\\...", "dlwin layout", "dlwin shot DLLONG.BMP",
           "dlwin focusdest on", "dlwin full=shown|", "dlwin focusdest off", "dlwin |C:\\...",
           f"delete {longname}",
           f"dl save {verylong}", f"go {dl}/size/5000", "wait 60", got(verylong, 5000), "dlwin |...BBBB",
           "dlwin BBBB.BIN|", f"dlwin \\{verylong}|", "dlwin layout", f"delete {verylong}",
           # closing when complete: a success closes the window, the status strip keeps the result
           "dlwin autoclose on", "inikey downloads:autoclose 1", "dl save P5.BIN", f"go {dl}/size/20000",
           "wait 60", got("P5.BIN", 20000), "dlwin none", "status Downloaded",
           # ... a failure does not
           "dl save P6.BIN", f"go {dl}/fail/1000", "wait 60", "dlwin Download failed.", "dlwin autoclose off",
           "dlwin press", "dlwin none",
           "mem end", "netstats", "disconnect", "quit"]

    srv, p0, p1, p2 = a.server, a.port, a.port + 1, a.port + 2
    nk = ["info", f"size {VW} {VH}", "mem start", "type scene.invalid/page", "wait 30", "netstate ready",
          f"endpoint {srv} {p0}",
          # invalid values: the dialog stays open with a message; nothing changes
          f"settings bad plaintext - {p0} -", f"settings bad plaintext bad_host! {p0} -",
          f"settings bad plaintext 300.1.2.3 {p0} -", f"settings bad plaintext {srv} 0 -",
          f"settings bad plaintext {srv} 65536 -", f"settings bad plaintext {srv} abc -",
          "netstate ready", f"endpoint {srv} {p0}", f"inikey port {p0}",
          # another server instance on another port: the session moves there
          f"settings ok plaintext {srv} {p1} -", "wait 30", "netstate ready", f"endpoint {srv} {p1}",
          f"inikey port {p1}", f"inikey server {srv}", "inikey transport plaintext", f"address {page}",
          # nothing listening on the port
          f"settings ok plaintext {srv} 8099 -", "wait 40", "netstate idle", "status Cannot connect",
          "status Check that the Splitweb server is running",
          # a program that is not a Splitweb server
          f"settings ok plaintext {srv} {p2} -", "wait 40", "netstate idle", "status not a Splitweb server",
          # no answer
          f"settings ok plaintext 192.0.2.1 {p0} -", "wait 40", "netstate idle", "status no answer in time",
          # a name that does not resolve
          f"settings ok plaintext nonexistent.invalid {p0} -", "wait 60", "netstate idle", "status Cannot connect",
          # corrected without restarting
          f"settings ok plaintext {srv} {p0} scene.invalid/rects", "wait 30", "netstate ready",
          f"endpoint {srv} {p0}", "inikey home scene.invalid/rects", f"address {page}",
          # a download open while the endpoint changes: confirmed, its partial file kept
          "dl save K1.BIN", f"go {dl}/size/30000000", "sleep 400",
          f"settings ok plaintext {srv} {p1} scene.invalid/rects", "wait 30", "netstate ready",
          "exists K1.BIN.part", "nofile K1.BIN", f"endpoint {srv} {p1}",
          # local fixture mode, and back
          f"settings ok none {srv} {p1} -", "netstate idle", "inikey transport none",
          "status Local fixture mode", "buttons 0 0 0 0",
          f"settings ok plaintext {srv} {p1} scene.invalid/rects", "wait 30", "netstate ready",
          "inikey transport plaintext", "mem end", "netstats", "disconnect", "quit"]
    nk2 = ["info", f"size {VW} {VH}", f"status Splitweb server {srv}:{p1}", f"endpoint {srv} {p1}",
           "inikey home scene.invalid/rects", "type scene.invalid/page", "wait 30", "netstate ready",
           f"address {page}", "disconnect", "quit"]

    imgs, rects2, slow2 = "http://scene.invalid/images-rgb555", "http://scene.invalid/rects", "http://test.invalid/slow"
    n01 = ["info", f"size {VW} {VH}", "mem start", "netstate idle", f"endpoint {a.server} {a.old_port}",
           # another protocol version: refused with the server's reason, twice
           "type scene.invalid/page", "wait 30", "netstate idle", "status incompatible protocol",
           f"status version {GS.P.VERSION[0]}.{GS.P.VERSION[1]}", f"status server speaks {a.old_version}",
           "mem refused1",
           "type scene.invalid/page", "wait 30", "netstate idle", "status incompatible protocol",
           f"status server speaks {a.old_version}", "mem refused2",
           # a 1.x build: refused; how it closes is logged only
           f"settings ok plaintext {a.server} {a.legacy_port} scene.invalid/page", "wait 30",
           "netstate idle", "mem refused3",
           # the server of this version: the settings move the session and request the home page
           f"settings ok plaintext {a.server} {a.port} scene.invalid/page", "wait 30", "netstate ready",
           f"endpoint {a.server} {a.port}", f"address {page}", "buttons 1 1 1 0", "mem doc1",
           # document replacement and images
           f"go {imgs}", "wait 30", f"address {imgs}", "mem images1",
           f"go {rects2}", "wait 30", f"address {rects2}",
           "back", "wait 30", f"address {imgs}", "mem images2",
           "forward", "wait 30", f"address {rects2}",
           "reload", "wait 30", f"address {rects2}", f"status Done: {rects2}",
           # STOP during a slow load: nothing follows, the shown document stays
           f"go {slow2}", "sleep 1000", "buttons 1 1 1 1", "stop", "buttons 1 1 1 0", "status Stopped.",
           "sleep 5500", f"address {rects2}", "netstate ready",
           # the image page once more: the server reuses the images the client holds
           f"go {imgs}", "wait 30", f"address {imgs}", "mem images3",
           "netstats", "disconnect", "netstate idle", "buttons 0 0 0 0", "mem end", "quit"]

    # the scroll position (D-115) on scene.invalid/sections: links in document
    # coordinates, clicked in window coordinates at the scroll position set before
    GS.scene_sections()
    sec = "http://scene.invalid/sections"
    top = GS.SECTION_TOP
    end_y = min(3150, 3200 - VH)

    def at(label, sy):
        x, y, w, h = GS.SECTION_LINKS[label]
        return f"click {int(x + w / 2)} {int(y + h / 2 - sy)}"
    nf = ["info", f"size {VW} {VH}", "mem start", "netstate idle",
          "type scene.invalid/sections#s3", "wait 30", "netstate ready", "docs 1", f"position 0 {top[2]}", f"address {sec}#s3",
          "scroll 1000", at("To section 4", 1000), "wait 30", "docs 1", f"position 0 {top[3]}",
          f"address {sec}#s4", f"status Done: {sec}#s4", "buttons 1 1 1 0",
          "back", "wait 30", "docs 1", f"position 0 {top[2]}", f"address {sec}#s3",
          "forward", "wait 30", "docs 1", f"position 0 {top[3]}", f"address {sec}#s4",
          "scroll 0", at("Missing target", 0), "wait 30", "docs 1", "position 0 0", f"address {sec}#missing",
          at("End of the page", 0), "wait 30", "docs 1", f"position 0 {end_y}", f"address {sec}#end",
          "mem fragments",
          "type scene.invalid/sections#s2", "wait 30", "docs 1", f"position 0 {top[1]}", f"address {sec}#s2",
          "reload", "wait 30", "docs 2", f"position 0 {top[1]}", f"address {sec}#s2",
          f"go {rects2}", "wait 30", "docs 3", "position 0 0", f"address {rects2}",
          "back", "wait 30", "docs 4", f"position 0 {top[1]}", f"address {sec}#s2",
          "mem end", "netstats", "disconnect", "netstate idle", "quit"]

    nr = ["info", f"size {VW} {VH}", "mem start", "shadow", "inputprobe on", "netstate idle"]
    for k, (addr, shot) in enumerate(((f"{a.pages}/text.html", "R1"), (f"{a.pages}/boxes.html", "R2"),
                                      ("news.ycombinator.com", "R3"),
                                      ("en.wikipedia.org/wiki/Intel_80486", "R4")), 1):
        nr += [f"type {addr}", "wait 120", "netstate ready", f"mem doc{k}", "paint 3",
               f"shot {shot}.BMP", "compare", "scrolltime 10 300", "scroll 0"]
    nr += ["scrollby 1500", "shot R5.BMP", "scroll 0",
           f"size {VW + 160} {VH + 100}", "wait 120", "mem resized", "shot R6.BMP", "compare",
           f"size {VW} {VH}", "wait 120", "mem end", "netstats", "disconnect", "mem closed", "quit"]

    pg = f"http://{a.pages}"
    ind = "indicator Unencrypted connection"
    nt = ["info", f"size {VW} {VH}", "mem start", "netstate idle", ind, "notitle PLAINTEXT",
          f"type {pg}/links.html", "wait 120", "netstate ready", "title Splitweb test: links - Splitweb",
          ind,
          f"type {pg}/almostempty.html", "wait 120", f"title {pg}/almostempty.html - Splitweb",
          "notitle links", ind,
          f"type {pg}/redirect?to=/text.html", "wait 120", "title Splitweb test: text - Splitweb",
          f"address {pg}/text.html", "notitle almostempty", "notitle redirect",
          f"type {pg}/redirect?to=/almostempty.html", "wait 120",
          f"title {pg}/almostempty.html - Splitweb", f"address {pg}/almostempty.html", "notitle redirect",
          "notitle text",
          f"type {pg}/status/404", "wait 120", "title status 404 - Splitweb", "notitle almostempty",
          "type http://127.0.0.1:8099/", "wait 120", "title could not be loaded", "notitle status 404", ind,
          "back", "wait 120", "title status 404 - Splitweb", "notitle could not be loaded",
          "back", "wait 120", f"title {pg}/almostempty.html - Splitweb", "notitle status 404",
          "forward", "wait 120", "title status 404 - Splitweb", "notitle almostempty",
          "reload", "wait 120", "title status 404 - Splitweb", ind,
          "mem end", "netstats", "disconnect", "netstate idle", ind,
          "settings ok none - - -", "indicator none", "notitle PLAINTEXT", "mem closed", "quit"]

    d1, d1t = d1_scripts(VW, VH, a.pages)
    for name, lines in (("D1.TXT", d1), ("D1T.TXT", d1t), ("NI.TXT", ni_script(VW, VH)), ("NQ.TXT", nq_script(VW, VH)), ("NQ8.TXT", nq_script(VW, VH, True)), ("N01.TXT", n01), ("NT.TXT", nt), ("NF.TXT", nf), ("NR.TXT", nr), ("NK.TXT", nk), ("NK2.TXT", nk2), ("N1.TXT", n1), ("NS.TXT", ns), ("NW.TXT", nw), ("NE.TXT", ne), ("NX.TXT", nx),
                        ("NB.TXT", nb), ("NC.TXT", nc), ("ND.TXT", nd), ("NL.TXT", nl), ("NP.TXT", np_), ("NH.TXT", nh),
                        ("NH2.TXT", nh[:1] + ["linkcursor builtin"] + nh[1:])):
        (out / name).write_text("\r\n".join(lines) + "\r\n", encoding="cp1252")
    (out / "NPROBES.JSN").write_text(json.dumps(nprobes, indent=1))
    print(f"network files in {out}: server {a.server}:{a.port}; {len(nprobes)} probed shots")


if __name__ == "__main__":
    main()
