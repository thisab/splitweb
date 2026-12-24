"""Protected content (D-249, D-255, D-262): switched off in Google Chrome's temporary profile, and if a page can use it all
the same, its pictures are kept out of every bitmap. Never a reason to refuse a browser or to end a session.

All screenshots of the server are taken here (Camera), so that no capture path can forget the second part. On Linux the
module that decrypts runs in a process of its own; while that process exists, and until the page load it was seen in ends,
videos, canvases (a page can copy a video into one) and frames are painted over in the decoded screenshot, before
anything is cut out of it. A picture that a page exports from a canvas and shows as an image file is not recognised."""
import base64
import io
import json
import os
import time

from .watch import CDM
from .world import World

SETTING = "webkit.webprefs.encrypted_media_enabled"
SETTINGS_PAGE = "chrome://settings/content/protectedContent"
LIMIT_S = 2.0               # for the settings page, all in all
PAINT = (192, 192, 192)
SHARE = 0.5                 # a bitmap painted over by at least this share is not sent: a placeholder instead
MOVED_PX = 1.0
MARGIN_PX = 2               # antialiasing at the edges
TAGS = ("video", "canvas", "iframe", "frame", "embed", "object")
GROUP = "splitweb-protected"

SET_JS = """new Promise(async (done) => { const p = %s, get = () => new Promise(r => chrome.settingsPrivate.getPref(p, r));
  await new Promise(r => chrome.settingsPrivate.setPref(p, false, '', r)); done((await get()).value) })""" % json.dumps(SETTING)
READY_JS = "document.readyState === 'complete' && typeof chrome === 'object' && !!chrome.settingsPrivate"

# The boxes of the elements in document coordinates; null: an effect on the way up can put their pixels elsewhere
BOXES_JS = """(...els) => { const out = [];
  for (const e of els) { if (!e || !e.isConnected || e.ownerDocument !== document) continue;
    const own = getComputedStyle(e);                // only then can a picture leave its element's box
    if (/^(video|canvas)$/.test(e.localName) && (own.overflowX === 'visible' || own.overflowY === 'visible'
        || (parseFloat((own.overflowClipMargin || '').split(' ').pop()) || 0) > 0)) return null;
    for (let a = e; a; a = a.assignedSlot || a.parentElement || (a.getRootNode && a.getRootNode().host)) {
      const s = getComputedStyle(a);
      if (s.filter !== 'none' || (s.webkitBoxReflect && s.webkitBoxReflect !== 'none')) return null; }
    const r = e.getBoundingClientRect();
    if (r.width > 0 && r.height > 0) out.push([r.left + scrollX, r.top + scrollY, r.right + scrollX, r.bottom + scrollY]); }
  return out; }"""


class Failed(Exception):
    pass


def has_module(exe):
    return os.path.isdir(os.path.join(os.path.dirname(exe), "WidevineCdm"))


def turn_off(bcdp, wait):
    """Switches protected content off through the browser's own settings page, in the default context of its temporary
    profile; contexts created from it follow. wait(ms) lets events arrive. Raises Failed."""
    end = time.monotonic() + LIMIT_S
    n = 0

    def call(sid, expression):
        nonlocal n
        n += 1
        got = []

        def on(e):
            if e.get("sessionId") == sid:
                m = json.loads(e["message"])
                if m.get("id") == n:
                    got.append(m)
        bcdp.on("Target.receivedMessageFromTarget", on)
        try:
            bcdp.send("Target.sendMessageToTarget", {"sessionId": sid, "message": json.dumps({
                "id": n, "method": "Runtime.evaluate",
                "params": {"expression": expression, "awaitPromise": True, "returnByValue": True}})})
            while not got:
                if time.monotonic() > end:
                    raise Failed("the settings page did not answer in time")
                wait(10)
        finally:
            bcdp.remove_listener("Target.receivedMessageFromTarget", on)
        return got[0].get("result", {}).get("result", {}).get("value")

    tid = None
    try:
        tid = bcdp.send("Target.createTarget", {"url": SETTINGS_PAGE, "newWindow": True})["targetId"]
        sid = bcdp.send("Target.attachToTarget", {"targetId": tid, "flatten": False})["sessionId"]
        while call(sid, READY_JS) is not True:
            wait(20)
        if call(sid, SET_JS) is not False:
            raise Failed("the setting did not change")
    except Failed:
        raise
    except Exception as e:
        raise Failed(str(e).splitlines()[0] if str(e) else type(e).__name__) from e
    finally:
        if tid:
            try:
                bcdp.send("Target.closeTarget", {"targetId": tid})
            except Exception:
                pass


class Camera:
    """The screenshots of one tab. A run of them is bracketed by begin() and end(): end() says whether to throw the
    pictures away and take them again, because the module came into use or elements were added meanwhile."""

    def __init__(self, page, cdp, running=None):
        """running(): whether the module's process exists; None: this browser has no such module."""
        self.page, self.cdp, self.running = page, cdp, running
        self.load = None            # the page load that the module was seen in
        self.hot, self.whole = False, False
        self.nodes, self.painted = [], []

    def register(self):
        """The one for this tab from now on, however a capture path comes to it."""
        self.page._splitweb_camera = self.cdp._splitweb_camera = self

    @classmethod
    def of(cls, page, cdp):
        """The tab's camera. Browser registers one for each of its tabs."""
        for holder in (cdp, page):
            c = getattr(holder, "_splitweb_camera", None)
            if isinstance(c, cls):
                return c
        return cls(page, cdp)

    def in_use(self):
        if self.running is None:
            return False
        if self.running():
            self.load = self.loader()
            return True
        return self.load is not None and self.load == self.loader()

    def loader(self):
        return self.cdp.send("Page.getFrameTree")["frameTree"]["frame"]["loaderId"]

    def begin(self):
        self.hot, self.whole, self.nodes, self.painted = self.in_use(), False, [], []
        if self.hot:
            self.nodes = self.find()

    def end(self):
        return self.find() != self.nodes if self.hot else self.in_use()

    def find(self):
        """backendNodeIds of the elements in all documents of the tab's own process, closed shadow trees included. If the
        page changes meanwhile, or anything else fails, the list is one that equals no other and paints everything over."""
        out = []
        try:
            self.cdp.send("DOM.enable")
            self.cdp.send("DOM.getDocument", {"depth": 0})
            for tag in TAGS:
                r = self.cdp.send("DOM.performSearch", {"query": f"<{tag}>", "includeUserAgentShadowDOM": True})
                if r["resultCount"]:
                    ids = self.cdp.send("DOM.getSearchResults", {"searchId": r["searchId"], "fromIndex": 0,
                                                                 "toIndex": r["resultCount"]})["nodeIds"]
                    out += [self.cdp.send("DOM.describeNode", {"nodeId": i})["node"]["backendNodeId"] for i in ids]
        except Exception:
            out = [object()]
        finally:
            try:
                self.cdp.send("DOM.disable")
            except Exception:
                pass
        return out

    def elsewhere(self, node):
        """Whether a node that this document's world does not know is gone or belongs to a frame, whose box is painted over.
        Nothing of the page's own scripts is asked, which could answer what they like."""
        try:
            self.cdp.send("DOM.resolveNode", {"backendNodeId": node, "objectGroup": GROUP})
        except Exception as e:
            return "No node with given id found" in str(e)
        todo = list(self.cdp.send("Page.getFrameTree")["frameTree"].get("childFrames", ()))
        while todo:
            f = todo.pop()
            if World(self.cdp, f["frame"]["id"]).resolve(node, GROUP):
                return True
            todo += f.get("childFrames", ())
        return False

    def boxes(self):
        """The boxes to paint over now, or None for everything. Elements inside a frame are covered by its box."""
        w = World(self.cdp)
        try:
            known = [(n, w.resolve(n, GROUP)) for n in self.nodes]
            if not all(o or self.elsewhere(n) for n, o in known):
                return None
            return w.call(BOXES_JS, [o for _, o in known], GROUP)
        except Exception:
            return None
        finally:
            w.release(GROUP)

    def shot(self, x, y, w, h, beyond=False):
        """The picture of a box of the page (px), as an RGB image of that size."""
        for last in (False, True):
            before = self.boxes() if self.hot else []
            r = self.cdp.send("Page.captureScreenshot", {
                "format": "png", "captureBeyondViewport": beyond, "clip": {"x": x, "y": y, "width": w, "height": h, "scale": 1}})
            after = self.boxes() if self.hot else []
            if self.still(before, after) or last:
                break
        return self.paint(base64.b64decode(r["data"]), x, y, w, h, before, after, beyond)

    def full_page(self, x, y, w, h):
        """The same through Playwright, which stops animations and lays the page out for the whole picture."""
        png = self.page.screenshot(full_page=True, type="png", animations="disabled", caret="hide",
                                   clip={"x": x, "y": y, "width": w, "height": h})
        return self.paint(png, x, y, w, h, [], [], True)

    def whole_page(self, w, h):
        """The page from its corner as PNG data, for a capture that keeps it."""
        from PIL import Image
        for _ in range(2):
            self.begin()
            img = self.full_page(0, 0, w, h)
            if not self.end():
                break
        else:
            img = Image.new("RGB", (w, h), PAINT)
        out = io.BytesIO()
        img.save(out, "PNG")
        return out.getvalue()

    @staticmethod
    def still(a, b):
        return a == b or a is not None and b is not None and len(a) == len(b) and all(
            abs(p - q) <= MOVED_PX for r, s in zip(a, b) for p, q in zip(r, s))

    def paint(self, png, x, y, w, h, before, after, beyond):
        from PIL import Image, ImageDraw
        img = Image.open(io.BytesIO(png)).convert("RGB")
        if img.size != (w, h):
            img = img.resize((w, h))
        if self.hot:
            # a picture beyond the viewport is laid out for itself: where things stood in it is unknown
            all_ = beyond or before is None or not self.still(before, after)
            draw = ImageDraw.Draw(img)
            for r in [(x, y, x + w, y + h)] if all_ else before + after:
                r = (max(int(r[0]) - MARGIN_PX, x), max(int(r[1]) - MARGIN_PX, y), min(int(r[2]) + 1 + MARGIN_PX, x + w),
                     min(int(r[3]) + 1 + MARGIN_PX, y + h))
                if r[0] < r[2] and r[1] < r[3]:
                    draw.rectangle((r[0] - x, r[1] - y, r[2] - x - 1, r[3] - y - 1), PAINT)
                    self.painted.append(r)
        return img

    def covered(self, box, since=0):
        """Whether so much of a box was painted over, in the pictures since then, that it says nothing."""
        x0, y0, x1, y1 = box
        cut = [(max(r[0], x0), max(r[1], y0), min(r[2], x1), min(r[3], y1)) for r in self.painted[since:]]
        cut = [r for r in cut if r[0] < r[2] and r[1] < r[3]]
        if not cut:
            return False
        from PIL import Image, ImageDraw
        m = Image.new("L", (x1 - x0, y1 - y0))
        d = ImageDraw.Draw(m)
        for r in cut:
            d.rectangle((r[0] - x0, r[1] - y0, r[2] - x0 - 1, r[3] - y0 - 1), 255)
        return m.histogram()[255] >= SHARE * (x1 - x0) * (y1 - y0)


def cdm_running(pids):
    """Whether one of these processes hosts the module that decrypts."""
    for pid in pids:
        try:
            with open(f"/proc/{pid}/cmdline", "rb") as f:
                if CDM.encode() in f.read():
                    return True
        except OSError:
            pass
    return False
