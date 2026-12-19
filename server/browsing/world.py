"""The capture's own JavaScript world (D-191 R1/C3): an isolated world of the page's main
frame (CDP Page.createIsolatedWorld, run through Runtime.evaluate and
Runtime.callFunctionOn). Scripts there share the page's DOM and layout but none of its
JavaScript objects: a page that replaces a prototype method, a getter or a global sees no
effect on what the capture reads, and the capture's own state (for example the overlay list
of bitmaps.OVERLAYS_JS) is invisible to the page.

One World per CDP session (World.of). Its execution context ends with the document: the
capture calls fresh() at each document boundary (the start of a capture, after a viewport
change), and a call never retries by itself, so a call that fails because the watchdog ended
a blocked renderer fails at once, as a page.evaluate() would (worker.Worker.watch)."""
import json
import math

WORLD_NAME = "splitweb-capture"
WORLDS_MAX = 64                     # worlds of frames kept per session (D-214)


class ScriptError(Exception):
    """A capture script threw, or its result could not be read."""


def _value(res):
    """The JSON value of a Runtime.RemoteObject returned by value."""
    if "value" in res:
        return res["value"]
    u = res.get("unserializableValue")
    if u is None:
        return None                     # undefined
    return {"NaN": math.nan, "Infinity": math.inf, "-Infinity": -math.inf, "-0": -0.0}.get(u)


class World:
    def __init__(self, cdp, frame_id=None):
        self.cdp = cdp
        self.frame_id = frame_id        # None: the session's main frame; else a frame of the session (D-214)
        self.ctx = None
        self.created = 0                # contexts created (for the log)

    @classmethod
    def of(cls, cdp, frame_id=None):
        """The world of the session's main frame, or of one of its frames (frame_id)."""
        ws = getattr(cdp, "_splitweb_worlds", None)
        if ws is None:
            ws = {}
            setattr(cdp, "_splitweb_worlds", ws)
        w = ws.get(frame_id)
        if w is None:
            if len(ws) >= WORLDS_MAX:   # frames of earlier page loads: dropped (holders keep theirs)
                for k in [k for k in ws if k is not None]:
                    del ws[k]
            w = ws[frame_id] = cls(cdp, frame_id)
        return w

    def fresh(self):
        """The next call creates a new world (a new document may have replaced the old one)."""
        self.ctx = None

    def context(self):
        if self.ctx is None:
            fid = self.frame_id or self.cdp.send("Page.getFrameTree")["frameTree"]["frame"]["id"]
            self.ctx = self.cdp.send("Page.createIsolatedWorld",
                                     {"frameId": fid, "worldName": WORLD_NAME})["executionContextId"]
            self.created += 1
        return self.ctx

    def _send(self, method, params):
        """params without the context, which is added. Never retried (see the module note)."""
        ctx = self.context()
        return self.cdp.send(method, dict(params, **({"contextId": ctx} if method == "Runtime.evaluate"
                                                     else {"executionContextId": ctx})))

    def run(self, src, arg=None, *, with_arg=None):
        """Calls the function expression src (with arg, if given) and returns its JSON result,
        awaiting a promise. Raises ScriptError if it throws."""
        has_arg = (arg is not None) if with_arg is None else with_arg
        expr = f"({src})({json.dumps(arg) if has_arg else ''})"
        r = self._send("Runtime.evaluate", {"expression": expr, "awaitPromise": True,
                                             "returnByValue": True})
        if "exceptionDetails" in r:
            d = r["exceptionDetails"]
            raise ScriptError(d.get("exception", {}).get("description") or d.get("text") or "script error")
        return _value(r.get("result", {}))

    def resolve(self, backend_node_id, group):
        """A remote object, in this world, for a DOM node of the snapshot (DOM.resolveNode), or
        None if the node is gone."""
        try:
            r = self._send("DOM.resolveNode", {"backendNodeId": backend_node_id, "objectGroup": group})
            return r["object"].get("objectId")
        except Exception:
            return None

    def call(self, fn, object_ids, group):
        """fn(...objects) in this world, by value; object_ids from resolve() (None skipped as null)."""
        glob = self._send("Runtime.evaluate", {"expression": "globalThis", "objectGroup": group})
        r = self.cdp.send("Runtime.callFunctionOn", {
            "functionDeclaration": fn, "objectId": glob["result"]["objectId"], "returnByValue": True,
            "awaitPromise": False,
            "arguments": [{"objectId": o} if o else {"value": None} for o in object_ids]})
        if "exceptionDetails" in r:
            raise ScriptError(r["exceptionDetails"].get("text") or "script error")
        return _value(r.get("result", {}))

    def call_on(self, fn, object_id, arg, group, extra=None):
        """fn(object, arg[, extra]) in this world, by value: arg is a JSON value, extra another
        object from resolve() (D-225: a label's control). Raises ScriptError if it throws."""
        glob = self._send("Runtime.evaluate", {"expression": "globalThis", "objectGroup": group})
        args = [{"objectId": object_id}, {"value": arg}]
        if extra is not None:
            args.append({"objectId": extra})
        r = self.cdp.send("Runtime.callFunctionOn", {
            "functionDeclaration": fn, "objectId": glob["result"]["objectId"], "returnByValue": True,
            "awaitPromise": False, "arguments": args})
        if "exceptionDetails" in r:
            raise ScriptError(r["exceptionDetails"].get("text") or "script error")
        return _value(r.get("result", {}))

    def nodes(self, expression, group):
        """{index: (backendNodeId, frameId or None)} of the elements of the array that expression
        evaluates to in this world (D-214: the elements a frame scan kept there)."""
        r = self._send("Runtime.evaluate", {"expression": expression, "objectGroup": group})
        oid = (r.get("result") or {}).get("objectId")
        if not oid:
            return {}
        props = self.cdp.send("Runtime.getProperties", {"objectId": oid, "ownProperties": True}).get("result", [])
        out = {}
        for p in props:
            v = p.get("value") or {}
            if p.get("name", "").isdigit() and v.get("objectId"):
                n = self.cdp.send("DOM.describeNode", {"objectId": v["objectId"]})["node"]
                out[int(p["name"])] = (n["backendNodeId"], n.get("frameId"))
        return out

    def release(self, group):
        try:
            self.cdp.send("Runtime.releaseObjectGroup", {"objectGroup": group})
        except Exception:
            pass
