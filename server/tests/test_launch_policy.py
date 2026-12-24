"""D-216. Run once per backend. The only origin is a private loopback fixture."""
import base64
import io
import os
from pathlib import Path
import unittest
from unittest.mock import patch

from PIL import Image

from browsing import launch_policy as policy
from browsing.chromium import Browser
from browsing.netguard import Policy
from tests import pagesrv


class Arguments(unittest.TestCase):
    def test_process_title(self):
        args = [b"chrome", b"--user-data-dir=/tmp/test profile", b"--remote-debugging-pipe"]
        for sep in (b" ", b"\0"):
            self.assertEqual(policy.arguments(sep.join(args) + b"\0\0"),
                             [a.decode() for a in args[1:]])

    def test_version_and_switch_drift(self):
        with patch.object(policy, "version", return_value="unknown"):
            self.assertRaises(policy.PolicyError, policy.check_driver)
        base = policy.COMMON + policy.SHELL + policy.REQUIRED + [
            "--user-data-dir=/tmp/playwright_test-1", "--enable-features=SkipListAccountsWithoutGaiaCookies"]
        policy.verify(base, [], "shell", policy.BROWSER_VERSION)
        self.assertRaises(policy.PolicyError, policy.verify, base, [], "shell", "unknown")
        for switch in ("--disable-features=HttpsUpgrades", "--disable-webgl", "--no-sandbox",
                       "--remote-debugging-port=0", "--disable-site-isolation-trials",
                       "--enable-unsafe-swiftshader", "--disable-ipc-flooding-protection"):
            with self.subTest(switch=switch):
                self.assertRaises(policy.PolicyError, policy.verify,
                                  base + [switch], [], "shell", policy.BROWSER_VERSION)
        for profile in ("", "/tmp/other", "playwright_x", "/tmp/playwright_x -no-sandbox", "/tmp/playwright_x/../y", "/tmp/playwright_x\n"):
            with self.subTest(profile=profile):
                self.assertRaises(policy.PolicyError, policy.verify, [a for a in base if not a.startswith("--user-data")] + [
                    "--user-data-dir=" + profile], [], "shell", policy.BROWSER_VERSION)
        for switch in ("--disable-webgl", "--remote-debugging-pipe"):
            self.assertRaises(policy.PolicyError, policy.verify, [a for a in base if a != switch],
                              [], "shell", policy.BROWSER_VERSION)


class BrowserPolicy(unittest.TestCase):
    def test_effective_policy(self):
        web = pagesrv.start()
        self.addCleanup(web.server_close)
        self.addCleanup(web.shutdown)
        port = web.server_address[1]
        b = Browser(Policy([("127.0.0.1", port)]), 320, 240)
        try:
            argv = policy.arguments(Path(f"/proc/{b.bpid}/cmdline").read_bytes())
            for arg in ["--remote-debugging-pipe", "--disable-webgl", "--disable-gpu", "--use-gl=disabled",
                        "--gpu-sandbox-start-early", "--gpu-sandbox-failures-fatal=yes", *b.guard.chromium_args()]:
                self.assertEqual(argv.count(arg), 1, arg)
            if b.backend != "shell":
                self.assertEqual("--ozone-platform=x11" in argv, b.backend == "headed")
            for arg in ("--no-sandbox", "--enable-unsafe-swiftshader", "--disable-ipc-flooding-protection",
                        "--disable-site-isolation-trials", "--ignore-certificate-errors"):
                self.assertNotIn(arg, set(a.partition("=")[0] for a in argv))
            disabled, = [a.partition("=")[2].split(",") for a in argv if a.startswith("--disable-features=")]
            self.assertTrue({"ThirdPartyStoragePartitioning", "HttpsUpgrades", "HttpsFirstBalancedModeAutoEnable",
                             "SuppressFullscreenFromUnfocusedView"}.isdisjoint(disabled))
            self.assertCountEqual(disabled, set(policy.DRIVER_DISABLED.split(",")) - policy.RESTORE)

            page = b.page
            page.goto(f"http://127.0.0.1:{port}/text.html", timeout=10000)
            page.set_content('<body style="margin:0"><canvas width=32 height=32></canvas>')
            self.assertTrue(page.evaluate("isSecureContext"))
            self.assertTrue(page.evaluate("navigator.webdriver"))
            self.assertEqual(page.evaluate("""() => {
                const ctx = document.querySelector('canvas').getContext('2d');
                ctx.fillStyle = '#12569a';
                ctx.fillRect(0, 0, 32, 32);
                return Array.from(ctx.getImageData(10,10,1,1).data);
            }"""), [18, 86, 154, 255])
            for kind in ("webgl", "experimental-webgl", "webgl2"):
                self.assertTrue(page.evaluate("k => document.createElement('canvas').getContext(k) === null",
                                              kind), kind)
            # WebGPU is separate. An exposed interface alone says nothing about an adapter.
            gpu = page.evaluate("""async () => {
                if (!navigator.gpu) return 'no interface';
                return Promise.race([
                    navigator.gpu.requestAdapter().then(a => a ? 'adapter available' : 'no adapter'),
                    new Promise(resolve => setTimeout(() => resolve('timeout'), 5000))
                ]);
            }""")
            print(f"{b.backend} WebGPU in a secure context: {gpu}", flush=True)
            self.assertNotEqual(gpu, "timeout")
            png = b.cdp.send("Page.captureScreenshot", {"format": "png", "captureBeyondViewport": False})
            with Image.open(io.BytesIO(base64.b64decode(png["data"]))) as shot:
                self.assertEqual(shot.size, (320, 240))
                self.assertEqual(shot.convert("RGB").getpixel((10, 10)), (18, 86, 154))
            self.assertIs(b.check_sandbox(), True)
            if b.backend != "shell":
                for kind, pid in b.processes():
                    if kind == "GPU":
                        for fd in Path(f"/proc/{pid}/fd").iterdir():
                            try:
                                target = os.readlink(fd)
                            except FileNotFoundError:   # already closed
                                continue
                            self.assertFalse(target.startswith("/dev/dri/"))
        finally:
            survivors = b.close()
        self.assertEqual(survivors, [])
