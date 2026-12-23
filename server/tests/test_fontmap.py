"""Font mapping (MAP_FONTS_JS): the same fonts as the earlier, interleaved form, with no
style read after a write, and a time bound (BENCHMARKS "Manual browsing triage").
Needs the sandbox; no ulimit -v.

Run from server/: ../.venv/bin/python -m unittest discover -s tests -t .
"""
import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)

import tests  # noqa: E402,F401  the browser asked for, checked (D-238)

# The form before the triage of 2026-12-09 (commit 364735d), as the reference: each
# element read, then written, in document order.
OLD_MAP_FONTS_JS = r"""() => {
  const CSS = '*, *::before, *::after { font-kerning: none !important; ' +
    'font-variant-ligatures: none !important; font-feature-settings: "kern" 0, "liga" 0 !important; }' +
    // a pseudo-element with a font of its own: an inline style cannot reach it, so the
    // element is marked and these rules map it
    ['before', 'after', 'marker'].map(p => ['Sans', 'Serif', 'Mono'].map(k =>
      `[data-sw-${p}="${k}"]::${p} { font-family: "Liberation ${k}" !important; }`).join(' ')).join(' ');
  const ICON = /icon|awesome|material|glyph|symbol|octicon|emoji|fontello|dashicons/i;
  const MONO = /mono|courier|consolas|menlo|monaco|code|lucida console|ui-monospace|sfmono/i;
  const SERIF = /^(times|georgia|garamond|palatino|cambria|charter|book antiqua|ui-serif)|serif/i;
  const counts = {sans: 0, serif: 0, mono: 0, icon: 0, shadow_roots: 0, pseudo: 0};
  const kind = (fam) => {
    const first = fam.split(',')[0].trim().replace(/^["']|["']$/g, '');
    if (ICON.test(first)) return null;
    if (MONO.test(first)) return 'Mono';
    if (SERIF.test(first) && !/sans/i.test(first)) return 'Serif';
    return 'Sans';
  };
  // the document, then every open shadow root in it (D-098): a page's style sheets do
  // not reach into a shadow tree, so each one gets the rule too; closed roots are not
  // reachable from the page and stay as they are
  const visit = (root, into) => {
    const st = document.createElement('style');
    st.textContent = CSS;
    into.appendChild(st);
    for (const el of root.querySelectorAll('*')) {
      if (el === st) continue;
      if (el.shadowRoot) { counts.shadow_roots++; visit(el.shadowRoot, el.shadowRoot); }
      const own = getComputedStyle(el).fontFamily;
      for (const p of ['before', 'after', 'marker']) {
        const cs = getComputedStyle(el, '::' + p);
        if (cs.content === 'none' || cs.content === 'normal' || cs.fontFamily === own) continue;
        const k = kind(cs.fontFamily);
        if (k) { el.setAttribute('data-sw-' + p, k); counts.pseudo++; }
      }
      const k = kind(own);
      if (!k) { counts.icon++; continue; }
      counts[k.toLowerCase()]++;
      el.style.setProperty('font-family', '"Liberation ' + k + '"', 'important');
    }
  };
  visit(document, document.head || document.documentElement);
  return counts;
}"""


# every element of the document and of its open shadow roots, in order (style elements
# left out): its font and the fonts of its pseudo-elements that have content
FINAL_JS = r"""() => {
  const out = [], roots = [document];
  for (let i = 0; i < roots.length; i++) {
    for (const el of roots[i].querySelectorAll('*')) {
      if (el.shadowRoot) roots.push(el.shadowRoot);
      if (el.tagName === 'STYLE') continue;
      const row = [el.tagName + (el.id ? '#' + el.id : ''), getComputedStyle(el).fontFamily];
      for (const p of ['before', 'after', 'marker']) {
        const cs = getComputedStyle(el, '::' + p);
        row.push(cs.content === 'none' || cs.content === 'normal' ? null : cs.fontFamily);
      }
      out.push(row);
    }
  }
  return out;
}"""

# records, in order, every style read and every write the mapping makes
TRACE_JS = r"""() => {
  const log = window.__swtrace = [];
  const gcs = window.getComputedStyle;
  window.getComputedStyle = function (...a) { log.push('r'); return gcs.apply(this, a); };
  const sa = Element.prototype.setAttribute;
  Element.prototype.setAttribute = function (...a) { log.push('w'); return sa.apply(this, a); };
  const sp = CSSStyleDeclaration.prototype.setProperty;
  CSSStyleDeclaration.prototype.setProperty = function (...a) { log.push('w'); return sp.apply(this, a); };
  const ac = Node.prototype.appendChild;
  Node.prototype.appendChild = function (...a) { log.push('w'); return ac.apply(this, a); };
}"""


class FontMapTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        from browsing.chromium import Browser
        from browsing.netguard import Policy
        import pagesrv
        cls.srv = pagesrv.start()
        cls.port = cls.srv.server_address[1]
        cls.browser = Browser(Policy([("127.0.0.1", cls.port)]), 640, 480)

    @classmethod
    def tearDownClass(cls):
        cls.browser.close()
        cls.srv.shutdown()

    def load(self):
        p = self.browser.page
        p.goto(f"http://127.0.0.1:{self.port}/fontmap.html", wait_until="load")
        return p

    def test_same_fonts_as_before(self):
        """Every element and pseudo-element ends with the font the interleaved form gave
        it, except the one case the new form maps on purpose: a ::before that declares
        its element's family while the element declares its parent's (#corner)."""
        from browsing.convert import MAP_FONTS_JS
        p = self.load()
        old_counts = p.evaluate(OLD_MAP_FONTS_JS)
        old = p.evaluate(FINAL_JS)
        p = self.load()
        new_counts = p.evaluate(MAP_FONTS_JS, 5000)
        new = p.evaluate(FINAL_JS)
        self.assertEqual(len(old), len(new))
        self.assertGreater(len(new), 400)
        diff = [(o, n) for o, n in zip(old, new) if o != n]
        self.assertEqual([o[0] for o, n in diff], ["SPAN#corner"], diff[:5])
        (o, n), = diff
        self.assertEqual(o[:2], n[:2])                      # the element itself: same
        self.assertIn("Georgia", o[2])                      # before: left on the page's font
        self.assertEqual(n[2], '"Liberation Serif"')        # now: mapped
        for k in ("sans", "serif", "mono", "icon", "shadow_roots"):
            self.assertEqual(old_counts[k], new_counts[k], k)
        self.assertEqual(new_counts["unread"], 0)
        # the shadow root, the slotted element, the marker and the icon font
        rows = {r[0]: r for r in new}
        self.assertEqual(rows["SPAN#corner"][1], '"Liberation Serif"')
        self.assertTrue(any(r[1] == '"Liberation Mono"' and r[2] == '"Liberation Mono"' for r in new))   # shadow .in
        # ::marker reports content "normal" for a default marker: neither form maps it
        self.assertTrue(all(r[1] in ('"Liberation Serif"', '"Liberation Sans"') for r in new if r[0] == "LI"))
        self.assertTrue(any(r[2] == "FontAwesome" for r in new))

    def test_reads_before_writes(self):
        """No style is read after the first write."""
        from browsing.convert import MAP_FONTS_JS
        p = self.load()
        p.evaluate(TRACE_JS)
        p.evaluate(MAP_FONTS_JS, 5000)
        trace = "".join(p.evaluate("window.__swtrace"))
        self.assertIn("r", trace)
        self.assertIn("w", trace)
        self.assertNotIn("r", trace[trace.index("w"):])
        # the interleaved form did read after writing
        p = self.load()
        p.evaluate(TRACE_JS)
        p.evaluate(OLD_MAP_FONTS_JS)
        trace = "".join(p.evaluate("window.__swtrace"))
        self.assertIn("r", trace[trace.index("w"):])

    def test_time_bound(self):
        """Past its budget the mapping stops reading; what was not read keeps its own font
        and is counted."""
        from browsing.convert import MAP_FONTS_JS
        p = self.load()
        before = p.evaluate(FINAL_JS)
        c = p.evaluate(MAP_FONTS_JS, -1)
        self.assertGreater(c["unread"], 400)
        self.assertEqual(c["sans"] + c["serif"] + c["mono"] + c["icon"], 0)
        after = p.evaluate(FINAL_JS)
        self.assertEqual([r[1] for r in before], [r[1] for r in after])


if __name__ == "__main__":
    unittest.main()
