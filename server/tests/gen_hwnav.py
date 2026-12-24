"""Writes NQ.TXT, the phase 2 hardware script for the Win32 client (D-094), with link
coordinates found on the live sites just before the run.

Usage (from the repository root): .venv/bin/python server/tests/gen_hwnav.py OUTDIR
         [--pages 127.0.0.1:8097]

Real pages change, so the coordinates of the links the script clicks are taken from the
server's own conversion (same Chromium, same viewport as the client: 640x400, and
800x500 after the resize). --pages is the browsing server's test origin serving
server/tests/pages through tests/pagesrv.py, as seen from the server. The script:
Wikipedia's Intel 80486 article, a link to another article (in the first screen), Back,
Forward, Reload, a link further down after scrolling, Hacker News typed, its "new" link
after a resize to 800x500, Back across both sites, Stop during a slow page (the test
origin), a link of the local page, a failed navigation and recovery.
"""
import argparse
import os
import sys
from pathlib import Path
from urllib.parse import urlsplit

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)

WIKI = "https://en.wikipedia.org/wiki/Intel_80486"
HN = "https://news.ycombinator.com/"


def regions(browser, url, w, h):
    from browsing.convert import Converter, capture
    from browsing.fonts import Fonts
    from render import CLIENT_FACES
    browser.resize(w, h)
    browser.page.goto(url, wait_until="load", timeout=30000)
    try:
        browser.page.wait_for_load_state("networkidle", timeout=3000)
    except Exception:
        pass
    cap, _ = capture(browser.page, browser.cdp)
    from swcore import imgenc as E
    conv = Converter(Fonts(), CLIENT_FACES, E.Policy(2))
    conv.prepare(cap, page=browser.page, cdp=browser.cdp)
    page, _ = conv.to_page(cap, cap["url"])
    return [([v / 64 for v in o["bounds"]], page.links[o["target_node"]])
            for o in page.objects if o["op"] == 0x0304]


def pick(regs, test, ymin, ymax):
    for (x, y, w, h), url in regs:
        if ymin <= y and y + h <= ymax and w >= 12 and test(url):
            return int(x + min(w / 2, 20)), int(y + h / 2), url
    raise SystemExit("no suitable link found")


def main():
    import ownhome
    ownhome.enter()
    ap = argparse.ArgumentParser()
    ap.add_argument("out")
    ap.add_argument("--pages", default="127.0.0.1:8097")
    a = ap.parse_args()
    from browsing.chromium import Browser
    from browsing.netguard import Policy
    b = Browser(Policy(), 640, 400)
    try:
        wr = regions(b, WIKI, 640, 400)
        art = lambda u: urlsplit(u).netloc == "en.wikipedia.org" and u.split("/wiki/")[-1].count(":") == 0 \
            and "/wiki/" in u and "#" not in u and "I486" not in u and "Intel_80486" not in u
        x1, y1, u1 = pick(wr, art, 230, 395)            # an article link in the first screen
        x2, y2, u2 = pick(wr, lambda u: art(u) and u != u1, 1200, 3000)   # one further down
        hr = regions(b, HN, 800, 500)
        x3, y3, u3 = pick(hr, lambda u: u.endswith("/newest"), 0, 60)
    finally:
        b.close()
    scroll = y2 - 150
    p = a.pages
    lines = ["info", "size 640 400", "mem start", "shadow", "inputprobe on", "netstate idle",
             "type en.wikipedia.org/wiki/Intel_80486", "wait 120", "netstate ready",
             "status Done: https://en.wikipedia.org/wiki/I486", "mem wiki",
             f"click {x1} {y1}", "wait 120", f"status Done: {u1.split('#')[0][:40]}", "mem article",
             "back", "wait 120", "status Done: https://en.wikipedia.org/wiki/I486",
             "forward", "wait 120", f"status Done: {u1.split('#')[0][:40]}",
             "reload", "wait 120", f"status Done: {u1.split('#')[0][:40]}",
             "back", "wait 120", "status Done: https://en.wikipedia.org/wiki/I486",
             f"scroll {scroll}", f"click {x2} {y2 - scroll}", "wait 120",
             # Wikipedia's layout varies between loads (banners): the link under the
             # point is followed, whichever article it is (the log names it)
             "status Done: https://en.wikipedia.org/wiki/", "mem scrolled",
             "type news.ycombinator.com", "wait 120", "status Done: https://news.ycombinator.com/",
             "size 800 500", "wait 120", f"click {x3} {y3}", "wait 120",
             "status Done: https://news.ycombinator.com/newest",
             "back", "wait 120", "status Done: https://news.ycombinator.com/",
             "back", "wait 120", "status Done: https://en.wikipedia.org/wiki/",
             "back", "wait 120", "status Done: https://en.wikipedia.org/wiki/I486",
             "size 640 400", "wait 120", "mem sites",
             # Stop during a slow page (20 s on the test origin)
             f"type {p}/links.html", "wait 120", f"address http://{p}/links.html",
             "click 310 20", "sleep 1500", "stop", "sleep 1500", "netstate ready",
             f"address http://{p}/links.html",
             "click 20 20", "wait 120", f"address http://{p}/text.html",
             # a failed navigation, then recovery
             "type nosuch.invalid", "wait 120", "address https://nosuch.invalid",
             "back", "wait 120", f"address http://{p}/text.html",
             "mem end", "netstats", "disconnect", "mem closed", "quit"]
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    (out / "NQ.TXT").write_text("\r\n".join(lines) + "\r\n", encoding="cp1252")
    print(f"NQ.TXT: article {u1} at {x1},{y1}; after scrolling {u2} at {x2},{y2}; HN {u3} at {x3},{y3}")


if __name__ == "__main__":
    main()
