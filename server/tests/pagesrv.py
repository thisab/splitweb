"""HTTP server for the browsing server's tests: the files of server/tests/pages, plus
  /slow?s=N[&to=PATH]   answers after N seconds (PATH's content, or a short page)
  /redirect?to=URL      302 to URL (relative or absolute)
  /status/N             an error page with status N
Usage (also for the hardware runs): python3 server/tests/pagesrv.py [--port 8097]
It listens on 127.0.0.1 only; the browsing server reaches it with --allow-test-origin."""
import argparse
import functools
import http.server
import os
import threading
import time
from urllib.parse import parse_qs, urlsplit

PAGES = os.path.join(os.path.dirname(os.path.abspath(__file__)), "pages")


class Handler(http.server.SimpleHTTPRequestHandler):
    def __init__(self, *a, **k):
        super().__init__(*a, directory=PAGES, **k)

    def log_message(self, *a):
        pass

    def page(self, code, body):
        data = body.encode()
        self.send_response(code)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        u = urlsplit(self.path)
        q = parse_qs(u.query)
        if u.path == "/slow":
            time.sleep(float(q.get("s", ["5"])[0]))
            to = q.get("to", [None])[0]
            if to:
                self.path = to
                return super().do_GET()
            return self.page(200, "<!DOCTYPE html><title>slow page</title><p>The slow page arrived.</p>")
        if u.path == "/redirect":
            self.send_response(302)
            self.send_header("Location", q.get("to", ["/"])[0])
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        if u.path.startswith("/status/"):
            code = int(u.path.split("/")[2])
            return self.page(code, f"<!DOCTYPE html><title>status {code}</title><p>Status {code}.</p>")
        return super().do_GET()


def start(port=0):
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", port), Handler)
    srv.daemon_threads = True
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return srv


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--port", type=int, default=8097)
    s = start(ap.parse_args().port)
    print(f"test pages on 127.0.0.1:{s.server_address[1]}", flush=True)
    try:
        threading.Event().wait()
    except KeyboardInterrupt:
        pass
