"""The launch rule on the browser's command line as the browser itself has it (D-245)."""
import unittest

from browsing import launch_policy as policy

BASE = policy.COMMON + policy.SHELL + policy.REQUIRED + ["--user-data-dir=/tmp/a b/playwright_x-Y1", "--enable-features=SkipListAccountsWithoutGaiaCookies"]
B, E = policy.MARKERS


class Inside(unittest.TestCase):
    def check(self, args, backend="headless"):
        policy.check_inside(" ".join(["/opt/x/chrome"] + args), [], backend, policy.BROWSER_VERSION)

    def test_accepted(self):
        self.check(BASE + [B, E])
        self.check(BASE + list(policy.HEADLESS_MAY) + [B, E])

    def test_refused(self):
        for name, args in {"no markers": BASE, "one marker": BASE + [B], "twice": BASE + [B, E, B, E],
                           "a switch of the settings page": BASE + [B, "--enable-unsafe-swiftshader", E],
                           "reversed": BASE + [E, B], "no sandbox": BASE + ["--no-sandbox", B, E],
                           "other value": BASE + ["--use-angle=gl", B, E],
                           "same addition twice": BASE + ["--noerrdialogs"] * 2 + [B, E],
                           "missing switch": BASE[1:] + [B, E], "debugging port": BASE + ["--remote-debugging-port=0", B, E]}.items():
            with self.subTest(name):
                self.assertRaises(policy.PolicyError, self.check, args)

    def test_the_shell(self):
        """The headless shell has no settings page and shows what it adds only inside."""
        for a in ([], [policy.SHELL_MAY_INSIDE[0]], list(policy.SHELL_MAY_INSIDE)):
            self.check(BASE + a, backend="shell")
        for a in ([B, E], ["--noerrdialogs"], ["--disable-gpu"], ["--ozone-platform=x11"], ["--no-sandbox"]):
            with self.subTest(a):
                self.assertRaises(policy.PolicyError, self.check, BASE + a, backend="shell")
        self.assertRaises(policy.PolicyError, policy.verify, BASE + ["--disable-gpu"], [], "shell", policy.BROWSER_VERSION)

    def test_forbidden_switches(self):
        self.assertEqual(policy.forbidden(["--type=renderer", "--no-first-run", "--no-zygote-sandbox"]), [])
        self.assertEqual(policy.forbidden(["--type=gpu-process", "--no-zygote=1", "--no-sandbox"]), ["--no-sandbox", "--no-zygote"])
        for args in (["-no-sandbox"], ["--type=renderer -no-sandbox"], ["--type=renderer --lang=x --no-sandbox"], ["--type=renderer\t-no-sandbox=1"]):
            self.assertEqual(policy.forbidden(args), ["--no-sandbox"], args)
        self.assertEqual(policy.forbidden(["--user-data-dir=/a-no-sandbox", "no-sandbox"]), [])

    def test_headed_adds_nothing(self):
        base = [a for a in BASE if a not in policy.SHELL]
        self.check(base + [B, E], backend="headed")
        self.assertRaises(policy.PolicyError, self.check, base + ["--noerrdialogs", B, E], backend="headed")


if __name__ == "__main__":
    unittest.main()
