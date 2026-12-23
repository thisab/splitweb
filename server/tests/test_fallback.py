"""D-217. HTTP fallback is a property of one schemeless request only."""
import socket
from types import SimpleNamespace
import unittest
from unittest.mock import Mock

from playwright.sync_api import Error, TimeoutError as PlaywrightTimeout

import tests  # noqa: F401  the browser asked for, checked (D-238)
from browse import BrowseSession
from browsing.chromium import Browser
from browsing.netguard import Policy
from browsing.worker import Worker, initial_refusal


class Fallback(unittest.TestCase):
    def test_request_scope(self):
        jobs = []
        s = BrowseSession(None, 1, SimpleNamespace())
        s.worker = SimpleNamespace(submit=jobs.append)
        s.go("site.invalid/path?q#part")
        self.assertEqual(jobs[-1]["alt"], "http://site.invalid/path?q#part")
        url = "https://site.invalid/path?q#part"
        self.assertEqual(s.history, [(url, url)])
        s.job, s.shown = None, 0
        s.on_reload({})
        self.assertIsNone(jobs[-1]["alt"])
        s.job = None
        s.go(url)
        self.assertIsNone(jobs[-1]["alt"])
        s.job = None
        s.go("http://site.invalid/path?q#part")
        self.assertEqual(jobs[-1]["url"], "http://site.invalid/path?q#part")
        self.assertIsNone(jobs[-1]["alt"])
        s.job = None
        s.on_back({})
        self.assertIsNone(jobs[-1]["alt"])

    def attempts(self, failure, events=None, requests=1, alt=True):
        w = Worker.__new__(Worker)
        w.a = SimpleNamespace(load_timeout=1)
        w.cur, w.current_gen, w.log = None, lambda: 1, lambda s: None
        b = w.browser = Mock(nav_requests=0)
        b.page.url = "about:blank"
        b.guard.take.side_effect = [[], [("connect_refused", "site.invalid:443")] if events is None
                                    else events, []]
        tried = []

        def goto(url, **kw):
            tried.append(url)
            b.nav_requests += requests
            if len(tried) == 1:
                raise failure

        b.page.goto.side_effect = goto
        err = w.navigate({"url": "https://site.invalid/", "gen": 1,
                          "alt": "http://site.invalid/" if alt else None})
        self.assertEqual(err is None, len(tried) == 2)
        return tried

    def test_no_downgrade_on_tls_integrity_or_unknown_failure(self):
        for name in ("CERT_AUTHORITY_INVALID", "CERT_DATE_INVALID", "CERT_COMMON_NAME_INVALID",
                     "SSL_PROTOCOL_ERROR", "SSL_BAD_RECORD_MAC_ALERT", "SSL_PINNED_KEY_NOT_IN_CERT_CHAIN",
                     "CONTENT_DECODING_FAILED", "CONTENT_LENGTH_MISMATCH", "HTTP2_PROTOCOL_ERROR",
                     "ABORTED", "CONNECTION_RESET", "FAILED"):
            with self.subTest(name=name):
                e = Error(f"Page.goto: net::ERR_{name} at https://site.invalid/net::ERR_CONNECTION_REFUSED")
                self.assertEqual(self.attempts(e), ["https://site.invalid/"])
        self.assertEqual(self.attempts(PlaywrightTimeout("timeout")), ["https://site.invalid/"])

    def test_only_initial_connection_refused(self):
        e = Error("Page.goto: net::ERR_TUNNEL_CONNECTION_FAILED at https://site.invalid/")
        self.assertEqual(self.attempts(e), ["https://site.invalid/", "http://site.invalid/"])
        self.assertEqual(len(self.attempts(e, events=[("connect_refused", "site.invalid:443")] * 2)), 2)
        self.assertEqual(len(self.attempts(e, alt=False)), 1)
        self.assertEqual(len(self.attempts(e, requests=2)), 1)
        for events in ([], [("refused", "site.invalid:443")], [("connect_refused", "other.invalid:443")],
                       [("allowed", "CONNECT"), ("connect_refused", "site.invalid:443")]):
            self.assertEqual(len(self.attempts(e, events=events)), 1)

    def test_guard_and_browser_agree_before_tls(self):
        # Reserve a port without listening. The local TCP stack refuses the guard's CONNECT.
        with socket.socket() as sock:
            sock.bind(("127.0.0.1", 0))
            host, port = sock.getsockname()
            b = Browser(Policy([(host, port)]), 320, 240)
            try:
                url = f"https://{host}:{port}/"
                b.guard.take()
                before = b.nav_requests
                with self.assertRaises(Error) as raised:
                    b.page.goto(url, timeout=10000)
                first = str(raised.exception).splitlines()[0]
                events = b.guard.take()
                self.assertEqual(b.nav_requests, before + 1)
                self.assertTrue(initial_refusal(url, first, events), (first, events))
            finally:
                survivors = b.close()
            self.assertEqual(survivors, [])
