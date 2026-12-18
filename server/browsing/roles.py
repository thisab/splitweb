"""ARIA roles that give an element a region kind (D-195, D-215): one table for the converter
(Python, from the snapshot's attributes) and for the scripts that read frames and check clicks
(JavaScript, ROLES_JS), so that the kind a region was given and the kind checked at the click
are decided by the same rule.

An element's role is the first token of its role attribute that names a WAI-ARIA role (WAI-ARIA
1.2 §5.4 and §7.1: the later tokens are fallbacks); tokens are compared in ASCII lower case.
Only elements without a kind of their own use it (links, form controls, buttons and summaries
keep theirs). Selection roles become CHECKBOX, with CHECKED when aria-checked is "true" ("mixed"
and "false" are sent unchecked: 0.5 has two states, and the image shows the third) and RADIO
for the radio roles."""
import re

BUTTON, CHECKBOX = 2, 4                 # convert.py region kinds
RF_CHECKED, RF_RADIO = 1, 2

# role -> (kind, flags): button (D-195), the selection roles (D-215)
ROLE_KINDS = {
    "button": (BUTTON, 0),
    "checkbox": (CHECKBOX, 0), "switch": (CHECKBOX, 0), "menuitemcheckbox": (CHECKBOX, 0),
    "radio": (CHECKBOX, RF_RADIO), "menuitemradio": (CHECKBOX, RF_RADIO),
}

# the non-abstract roles of WAI-ARIA 1.2, with those added by the 1.3 drafts; the roles of the
# DPUB-ARIA and Graphics ARIA modules are recognised by their prefixes
ARIA_ROLES = frozenset("""
alert alertdialog application article banner blockquote button caption cell checkbox code
columnheader combobox comment complementary contentinfo definition deletion dialog directory
document emphasis feed figure form generic grid gridcell group heading image img insertion
link list listbox listitem log main mark marquee math menu menubar menuitem menuitemcheckbox
menuitemradio meter navigation none note option paragraph presentation progressbar radio
radiogroup region row rowgroup rowheader scrollbar search searchbox sectionfooter
sectionheader separator slider spinbutton status strong subscript suggestion superscript
switch tab table tablist tabpanel term textbox time timer toolbar tooltip tree treegrid
treeitem
""".split())
ROLE_PREFIXES = ("doc-", "graphics-")
_WS = re.compile(r"[ \t\n\f\r]+")
_UPPER = str.maketrans("ABCDEFGHIJKLMNOPQRSTUVWXYZ", "abcdefghijklmnopqrstuvwxyz")


def role_of(value):
    """The element's role from its role attribute value, or None."""
    for t in _WS.split((value or "").translate(_UPPER)):
        if t in ARIA_ROLES or any(t.startswith(p) and len(t) > len(p) for p in ROLE_PREFIXES):
            return t
    return None


def aria_true(value):
    """An ARIA state attribute's value is "true" (ASCII whitespace and case ignored)."""
    return (value or "").strip(" \t\n\f\r").translate(_UPPER) == "true"


def role_kind(role, aria_checked):
    """(kind, flags) of an element with this role, or None."""
    k = ROLE_KINDS.get(role)
    if k is None:
        return None
    kind, flags = k
    if kind == CHECKBOX and aria_true(aria_checked):
        flags |= RF_CHECKED
    return kind, flags


def _js():
    roles = " ".join(sorted(ARIA_ROLES))
    kinds = ", ".join(f"{r}: [{k}, {f}]" for r, (k, f) in sorted(ROLE_KINDS.items()))
    pre = ", ".join(f"'{p}'" for p in ROLE_PREFIXES)
    return r"""
  const ARIA_ROLES = new Set('""" + roles + r"""'.split(' '));
  const ROLE_KINDS = {""" + kinds + r"""};
  const lowA = (s) => s.replace(/[A-Z]/g, (c) => String.fromCharCode(c.charCodeAt(0) + 32));
  function roleOf(e) {
    for (const t of lowA(e.getAttribute('role') || '').split(/[ \t\n\f\r]+/))
      if (ARIA_ROLES.has(t) || [""" + pre + r"""].some((p) => t.startsWith(p) && t.length > p.length)) return t;
    return null;
  }
  // [kind, flags] of an element by its role, or null (roles.role_kind)
  function roleKind(e) {
    const r = roleOf(e);
    if (r === null || !Object.prototype.hasOwnProperty.call(ROLE_KINDS, r)) return null;
    const k = ROLE_KINDS[r];
    return [k[0], k[1] | (k[0] === 4 && ariaTrue(e, 'aria-checked') ? 1 : 0)];
  }
  // an ARIA state attribute that is "true" (aria_true)
  function ariaTrue(e, name) {
    return lowA((e.getAttribute(name) || '').replace(/^[ \t\n\f\r]+|[ \t\n\f\r]+$/g, '')) === 'true';
  }
"""


ROLES_JS = _js()
