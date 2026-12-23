"""Milestone 2 headless fingerprint assessment (report only, no masking).

Loads one reference site in two execution modes:
  headless    the bundled Chrome Headless Shell (Playwright's default)
  headed      the bundled full Chromium with a window; run under Xvfb (xvfb-run)
each with two configurations:
  default     no overrides
  configured  the User-Agent override of D-007 ("HeadlessChrome/" replaced by "Chrome/")
and records what the site can see:
  - the User-Agent and Sec-CH-UA* request headers actually sent with the navigation
    (read from the request, so no third-party echo service is needed);
  - navigator.userAgent, navigator.userAgentData (low- and high-entropy values) and
    navigator.webdriver.

Usage:
  .venv/bin/python spikes/m2/fingerprint.py                          headless only
  xvfb-run -a .venv/bin/python spikes/m2/fingerprint.py --headed     both modes
Writes spikes/out/m2/fingerprint.json.
"""
import json
import sys
from pathlib import Path

from playwright.sync_api import sync_playwright

OUT = Path(__file__).resolve().parent.parent / "out" / "m2"
URL = "https://en.wikipedia.org/wiki/Intel_80486"

JS = """async () => {
  const d = navigator.userAgentData;
  let high = null;
  if (d) {
    try { high = await d.getHighEntropyValues(['architecture', 'bitness', 'model', 'platformVersion',
                                                'fullVersionList', 'uaFullVersion', 'wow64']); }
    catch (e) { high = String(e); }
  }
  return {userAgent: navigator.userAgent, webdriver: navigator.webdriver,
          userAgentData: d ? {brands: d.brands, mobile: d.mobile, platform: d.platform} : null,
          highEntropy: high};
}"""


def run(p, override, headless=True):
    browser = p.chromium.launch(headless=headless)
    kw = {"viewport": {"width": 800, "height": 600}}
    if override:
        probe = browser.new_page()
        kw["user_agent"] = probe.evaluate("navigator.userAgent").replace("HeadlessChrome/", "Chrome/")
        probe.close()
    page = browser.new_page(**kw)
    sent = {}

    def on_request(req):
        if req.is_navigation_request() and req.frame == page.main_frame and not sent:
            h = req.all_headers()
            sent.update({k: v for k, v in h.items() if k == "user-agent" or k.startswith("sec-ch-ua")})

    page.on("request", on_request)
    page.goto(URL, wait_until="load", timeout=60000)
    js = page.evaluate(JS)
    out = {"chromium": browser.version, "headless": headless,
           "configured_user_agent": kw.get("user_agent"),
           "request_headers": sent, "js": js}
    browser.close()
    return out


def main():
    sys.exit("disabled: this experiment opened websites with Playwright's pinned browser, which now opens "
             "local test pages only (D-235)")
    OUT.mkdir(parents=True, exist_ok=True)
    with sync_playwright() as p:
        res = {"default": run(p, False), "configured": run(p, True)}
        if "--headed" in sys.argv[1:]:
            res["headed_default"] = run(p, False, headless=False)
            res["headed_configured"] = run(p, True, headless=False)
    (OUT / "fingerprint.json").write_text(json.dumps(res, indent=1))
    print(json.dumps(res, indent=1))


if __name__ == "__main__":
    main()
