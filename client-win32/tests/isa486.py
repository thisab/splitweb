"""Instruction-set check of 32-bit x86 code against the 486 integer and 387 sets (D-064).

An allow-list: every decoded instruction must be on the 486/387 list below, with operands that
name only 486/387 registers. Anything else fails: instructions of later processors, unknown
mnemonics, undecodable bytes ("(bad)") and prefix bytes with no instruction.

Code and data. The checker decodes only the code ranges it is given (for the client, the CODE
segments of the linker map). Data embedded in code is left out only in two forms whose
recognition is structural:
- jump tables: a run of dwords that all point into the code ranges, starting at an address
  that an instruction uses as the base of a scaled index ("[reg*4+TABLE]"). With the image's
  base relocations (a PE executable), the indexing jumps are also found in the bytes
  themselves ("FF 24 SIB disp32" with a relocated disp32 that names code), because a table
  that precedes its jump can make the first decoding swallow the jump; each dword of the run
  must then also be a relocation site, so a run cannot extend into the code that follows it
  (the first dword of an instruction is never a relocation site: it starts with the opcode);
  and every table must be confirmed by an indexing instruction of the final decoding. A table
  that is not confirmed is decoded as code; a relocated indexing site whose table is never
  confirmed is reported;
- text: a run of at least MIN_TEXT printable ASCII bytes (0x20-0x7E, tab, CR, LF) ended by
  NUL bytes, where execution cannot fall into it: it follows an unconditional transfer (ret,
  jmp) of the first decoding, possibly after padding (0x00, 0x90, 0xCC), the start of a code
  range, or another data region. (A printable immediate operand inside code is therefore not
  taken for text.)
Why leaving text out cannot hide a later instruction: in 32-bit code every instruction beyond
the 486/387 sets begins with, or contains as its opcode byte, 0x0F (the two-byte escape: MMX,
SSE, CMOV, CPUID, RDTSC, CMPXCHG8B, UD2, ...), an x87 escape 0xD8-0xDF (FCOMI, FCMOV, FISTTP),
or a VEX/EVEX prefix (0xC4, 0xC5, 0x62) followed by a byte of 0xC0 or more. None of these bytes
is printable ASCII, so a text run never contains such an instruction, and decoding restarts at
the first byte after it. Jump tables are recognised only where an instruction indexes them and
every dword is a code address. Any other data in code is decoded as instructions and, if it
decodes to something outside the list, is reported for review (never passed silently).

Limits. Decoding is a linear sweep by objdump, which is trusted. Data that is neither a
recognised jump table nor text is decoded as code; it can absorb the first bytes of the code
that follows it (for example a stray "push imm32" byte), so an instruction right after such data
may be decoded wrongly. Given the starts of the linked modules' code contributions (boundaries),
the sweep restarts at each of them, so an alignment byte at the end of one module cannot absorb
the first instruction of the next (a 0x00 after a RET decodes as "add r/m8, r8" and takes the
following byte as its ModRM). The data rules above still use the code ranges themselves: a module
start is not taken as a place where execution cannot fall. The Win32 check requires each ambiguous decoding to match a reviewed
OpenWatcom archive member, segment offset, mnemonic and bytes.

Dispatched regions (D4). check() accepts regions where one more instruction class is allowed:
- "mmx": the original MMX set (Pentium MMX, 47 mnemonics, MM0-MM7 operands) in addition to the
  486 integer set, and no x87 at all (MMX registers alias the x87 stack). No MMX extension
  (pshufw, pmulhuw, pavgb, ...), SSE register (XMM) or 3DNow! instruction is on the list.
- "cpuid": the 486/387 sets and CPUID, for the one CPU-detection routine.
Outside every region the 486/387 list applies unchanged. emms_problems() checks, by a linear
scan of each MMX function, that no RET is reached after an MMX instruction without an EMMS.

Requires GNU objdump (Intel syntax).
"""
import re
import subprocess

MIN_TEXT = 6

PREFIXES = {"lock", "rep", "repz", "repnz", "repe", "repne", "cs", "ds", "es", "fs", "gs", "ss",
            "data16", "addr16", "data32", "addr32"}

# 8086 to 486 integer instructions, as GNU objdump names them in Intel syntax
I486 = set("""
aaa aad aam aas adc add and arpl bound bsf bsr bswap bt btc btr bts call cbw cwde cwd cdq clc
cld cli clts cmc cmp cmps cmpsb cmpsw cmpsd cmpxchg daa das dec div enter hlt idiv imul in inc
ins insb insw insd int int3 into invd invlpg iret iretd iretw ja jae jb jbe jc jcxz jecxz je jg
jge jl jle jna jnae jnb jnbe jnc jne jng jnge jnl jnle jno jnp jns jnz jo jp jpe jpo js jz jmp
lahf lar lds lea leave les lfs lgdt lgs lidt lldt lmsw lods lodsb lodsw lodsd loop loope loopne
loopz loopnz lsl lss ltr mov movs movsb movsw movsd movsx movzx mul neg nop not or out outs
outsb outsw outsd pop popa popad popaw popf popfd popfw push pusha pushad pushaw pushf pushfd
pushfw rcl rcr ret retf retd retw lret rol ror sahf sal sar sbb scas scasb scasw scasd seta
setae setb setbe setc sete setg setge setl setle setna setnae setnb setnbe setnc setne setng
setnge setnl setnle setno setnp setns setnz seto setp setpe setpo sets setz sgdt shl shld shr
shrd sidt sldt smsw stc std sti stos stosb stosw stosd str sub test verr verw wait wbinvd xadd
xchg xlat xlatb xor jmpf callf ljmp lcall
""".split())

# the 387 set (with the no-wait forms objdump prints)
X387 = set("""
f2xm1 fabs fadd faddp fbld fbstp fchs fclex fnclex fcom fcomp fcompp fcos fdecstp fdiv fdivp
fdivr fdivrp ffree fiadd ficom ficomp fidiv fidivr fild fimul fincstp finit fninit fist fistp
fisub fisubr fld fld1 fldcw fldenv fldl2e fldl2t fldlg2 fldln2 fldpi fldz fmul fmulp fnop
fpatan fprem fprem1 fptan frndint frstor fnrstor fsave fnsave fscale fsin fsincos fsqrt fst
fstcw fnstcw fstenv fnstenv fstp fstsw fnstsw fsub fsubp fsubr fsubrp ftst fucom fucomp
fucompp fwait fxam fxch fxtract fyl2x fyl2xp1
""".split())

ALLOWED = I486 | X387

# the original MMX set (Intel Pentium with MMX technology): 57 opcodes, 47 mnemonics as objdump
# names them; nothing from the later integer extensions (SSE), SSE2 or 3DNow!
MMX = set("""
emms movd movq packssdw packsswb packuswb paddb paddw paddd paddsb paddsw paddusb paddusw pand
pandn pcmpeqb pcmpeqw pcmpeqd pcmpgtb pcmpgtw pcmpgtd pmaddwd pmulhw pmullw por psllw pslld psllq
psraw psrad psrlw psrld psrlq psubb psubw psubd psubsb psubsw psubusb psubusw punpckhbw punpckhwd
punpckhdq punpcklbw punpcklwd punpckldq pxor
""".split())

# what each kind of dispatched region allows
REGION_ALLOWED = {"mmx": I486 | MMX, "cpuid": ALLOWED | {"cpuid"}}

# On the list, but warrant review in a Win32 application. The runtime uses some of these
# (e.g. VERR in longjmp), and the linear sweep also decodes data as some of them.
UNUSUAL = set("""
arpl in out ins insb insw insd outs outsb outsw outsd bound into hlt cli sti lgdt lidt lldt ltr
lmsw clts invd invlpg wbinvd sgdt sidt sldt smsw str verr verw lar lsl iret iretd iretw aaa aas
daa das aam aad lds les lfs lgs lss int int3
""".split())

# registers and operand sizes that do not exist on a 486/387 (and in MMX regions, all but MM0-7)
_BAD = (r"[xyz]mm\d+|k[0-7]|bnd[0-3]|cr(?:[4-9]|1[0-5])|"
        r"[xyz]mmword|r(?:[89]|1[0-5])[dwb]?|r[a-ds][xip]|r[sd]i")
BAD_OPERAND = re.compile(r"\b(mm[0-7]|" + _BAD + r")\b", re.I)
BAD_OPERAND_MMX = re.compile(r"\b(" + _BAD + r")\b", re.I)

LINE = re.compile(r"^\s*([0-9a-f]+):\t([0-9a-f ]+)\t?(.*)$")


def objdump(path, start=None, stop=None, binary=False, vma=0):
    """[(address, bytes, text)] of objdump's Intel-syntax disassembly. vma: the address of the
    first byte of a raw (binary) file."""
    cmd = ["objdump", "-d", "-M", "intel", "-w"]
    if binary:
        cmd = ["objdump", "-D", "-b", "binary", "-m", "i386", "-M", "intel", "-w"]
        if vma:
            cmd.append(f"--adjust-vma={vma:#x}")
    if start is not None:
        cmd.append(f"--start-address={start:#x}")
    if stop is not None:
        cmd.append(f"--stop-address={stop:#x}")
    r = subprocess.run(cmd + [path], capture_output=True, text=True, env={"LC_ALL": "C"})
    if r.returncode != 0:
        raise SystemExit(f"objdump failed: {r.stderr.strip()}")
    out = []
    for ln in r.stdout.splitlines():
        m = LINE.match(ln)
        if not m:
            continue
        try:
            raw = bytes.fromhex(m.group(2).replace(" ", ""))
        except ValueError:
            continue
        out.append((int(m.group(1), 16), raw, m.group(3).strip()))
    return out


def classify(text, region=None):
    """(kind, mnemonic): kind is 'ok', 'beyond' (decoded, not on the list), 'unknown'
    ('(bad)' or nothing but prefixes). region: None (486/387), "mmx" or "cpuid"."""
    if not text or text.startswith("(bad)"):
        return "unknown", "(bad)"
    if text.startswith(".byte") or text.startswith(".word"):
        return "unknown", "undecoded bytes"
    toks = text.replace(",", " ").split()
    i = 0
    while i < len(toks) and toks[i] in PREFIXES:
        i += 1
    if i == len(toks):
        return "unknown", "prefix only: " + " ".join(toks)
    mn = toks[i]
    if mn not in (REGION_ALLOWED[region] if region else ALLOWED):
        return "beyond", mn
    if mn == "nop" and len(toks) > i + 1:
        return "beyond", "nop (multi-byte form, P6)"
    if (BAD_OPERAND_MMX if region == "mmx" else BAD_OPERAND).search(" ".join(toks[i + 1:])):
        return "beyond", mn + " (operand)"
    return "ok", mn


def region_of(regions, a):
    """The kind of the dispatched region holding address a, or None."""
    for s, e, kind in regions or ():
        if s <= a < e:
            return kind
    return None


def _in(ranges, a):
    return any(s <= a < e for s, e in ranges)


# SIB bytes of [reg*4+disp32] with no base register (index eax, ecx, edx, ebx, ebp, esi, edi)
INDEXED_SIB = frozenset((0x85, 0x8D, 0x95, 0x9D, 0xAD, 0xB5, 0xBD))
TABLE_REF = re.compile(r"\[[a-z]{2,3}\*4\+0x([0-9a-f]+)\]")


def table_refs(lines):
    """Table addresses that decoded instructions use as the base of a scaled index."""
    return {int(m.group(1), 16) for _, _, text in lines for m in TABLE_REF.finditer(text)}


def indexed_jump_sites(image, ranges, relocs):
    """[(site, table)] of "jmp DWORD PTR [reg*4+disp32]" encodings (FF 24 SIB disp32) in the bytes
    of the code ranges, whatever any decoding made of them, whose disp32 field is a base
    relocation site and names a code address. Empty without relocations."""
    if not relocs:
        return []
    out = []
    for s, e in ranges:
        data = image(s, e - s)
        i = data.find(b"\xff\x24")
        while i != -1:
            if i + 7 <= len(data) and data[i + 2] in INDEXED_SIB and s + i + 3 in relocs:
                t = int.from_bytes(data[i + 3:i + 7], "little")
                if _in(ranges, t):
                    out.append((s + i, t))
            i = data.find(b"\xff\x24", i + 1)
    return out


def jump_tables(image, ranges, refs, relocs=None, exclude=()):
    """{table: end} for each referenced address in code: the run of dwords that point into the
    code ranges (and, with relocations, are each a relocation site)."""
    out = {}
    for t in sorted(refs):
        if t in exclude or not _in(ranges, t):
            continue
        end = t
        while True:
            b = image(end, 4)
            if len(b) < 4 or not _in(ranges, int.from_bytes(b, "little")):
                break
            if relocs is not None and end not in relocs:
                break
            end += 4
        if end > t:
            out[t] = end
    return out


def data_regions(image, ranges, lines, relocs=None, exclude=()):
    """[(start, end, kind)] of jump tables and text inside the code ranges. image(a, n) returns
    the n bytes at address a (or fewer at the end of a range). relocs: the base relocation
    sites (or None); exclude: table addresses not to leave out (not confirmed)."""
    refs = table_refs(lines) | {t for _, t in indexed_jump_sites(image, ranges, relocs)}
    found = [(t, end, "jump table") for t, end in jump_tables(image, ranges, refs, relocs, exclude).items()]
    # text: only where execution cannot fall into it: right after an unconditional transfer
    # (ret, jmp, ...) of the first decoding, after padding (0x00, 0x90, 0xCC) following one,
    # at the start of a code range, or after another data region
    stops = {a + len(raw) for a, raw, t in lines
             if t.split()[:1] and t.split()[0] in ("ret", "retf", "retd", "retw", "lret", "jmp",
                                                    "ljmp", "jmpf", "iret", "iretd", "iretw")}
    printable = set(range(0x20, 0x7F)) | {9, 10, 13}
    for s, e in ranges:
        data = image(s, e - s)
        ends = {b for _, b, _ in found}
        i = 0
        while i < len(data):
            if data[i] in printable:
                j = i
                while j < len(data) and data[j] in printable:
                    j += 1
                if j - i >= MIN_TEXT and j < len(data) and data[j] == 0:
                    p = i
                    while p > 0 and data[p - 1] in (0x00, 0x90, 0xCC) and s + p not in stops \
                            and s + p not in ends:
                        p -= 1
                    if p == 0 or s + p in stops or s + p in ends:
                        k = j
                        while k < len(data) and data[k] == 0:
                            k += 1
                        found.append((s + p, s + k, "text"))
                        ends.add(s + k)
                        i = k
                        continue
                i = j
            else:
                i += 1
    found.sort()
    merged = []
    for a, b, kind in found:
        if merged and a <= merged[-1][1]:
            pa, pb, pk = merged[-1]
            merged[-1] = (pa, max(pb, b), pk if pk == kind else pk + "+" + kind)
        else:
            merged.append((a, b, kind))
    return merged


def _split(ranges, boundaries):
    """The ranges, cut at each boundary that falls inside one."""
    cuts = sorted(boundaries)
    out = []
    for s, e in ranges:
        cur = s
        for c in cuts:
            if cur < c < e:
                out.append((cur, c))
                cur = c
        out.append((cur, e))
    return out


def _pieces(ranges, data):
    pieces = []
    for s, e in ranges:
        cur = s
        for a, b, _ in data:
            if b <= s or a >= e:
                continue
            if cur < a:
                pieces.append((cur, a))
            cur = max(cur, b)
        if cur < e:
            pieces.append((cur, e))
    return pieces


def check(path, ranges, image, binary=False, regions=None, relocs=None, vma=0, boundaries=()):
    """Decodes the code ranges, leaves out the data regions and classifies every instruction.
    regions: [(start, end, "mmx" | "cpuid")], dispatched regions (see above). relocs: the set of
    base relocation sites of a PE image, or None (raw code: no byte-level table discovery).
    Returns {"counts": {mnemonic: n}, "problems": [(address, kind, mnemonic, text)],
    "ambiguous": [(address, mnemonic, bytes)], "data": [(start, end, kind)],
    "lines": [(address, bytes, text)] of the final decoding, "tables": {table: end} confirmed,
    "unconfirmed": [table], "sites": [(site, table)] found in the bytes}. boundaries: addresses
    where decoding restarts (the starts of the modules' code contributions)."""
    first = []
    for s, e in _split(ranges, boundaries):
        first += objdump(path, s, e, binary, vma)
    sites = indexed_jump_sites(image, ranges, relocs)
    exclude = set()
    for _ in range(8):
        data = data_regions(image, ranges, first, relocs, exclude)
        tables = jump_tables(image, ranges, table_refs(first) | {t for _, t in sites}, relocs, exclude)
        decoded = []
        for s, e in _split(_pieces(ranges, data), boundaries):
            decoded += objdump(path, s, e, binary, vma)
        unconfirmed = set(tables) - table_refs(decoded)
        if not unconfirmed:
            break
        exclude |= unconfirmed      # decoded as code in the next round
    else:
        raise RuntimeError("jump table confirmation did not settle")
    counts, problems, ambiguous = {}, [], []
    confirmed = {t: e for t, e in tables.items() if t not in exclude}
    for site, t in sites:
        if t not in confirmed:
            problems.append((site, "unknown", "unconfirmed jump table",
                             f"relocated indexed jump to {t:#x}: no decoded instruction indexes it"))
    for addr, raw, text in decoded:
        kind, mn = classify(text, region_of(regions, addr))
        if kind == "ok":
            counts[mn] = counts.get(mn, 0) + 1
            if mn in UNUSUAL:
                ambiguous.append((addr, mn, raw))
        else:
            problems.append((addr, kind, mn, text))
    return {"counts": counts, "problems": problems, "ambiguous": ambiguous, "data": data,
            "lines": decoded, "tables": confirmed, "unconfirmed": sorted(exclude), "sites": sites}


def emms_problems(lines, starts):
    """[(address, text)] of the RETs reached, in a linear scan, after an MMX instruction with no
    EMMS since. lines: the decoding of the MMX regions; starts: their function entry addresses
    (the state is clean at each). A structural check, not a control-flow proof: the run-time
    tests execute x87 code after every MMX routine."""
    bad, dirty = [], False
    starts = set(starts)
    for addr, _, text in lines:
        if addr in starts:
            dirty = False
        toks = text.replace(",", " ").split()
        mn = next((t for t in toks if t not in PREFIXES), "")
        if mn == "emms":
            dirty = False
        elif mn in MMX:
            dirty = True
        elif mn in ("ret", "retd", "retw", "lret", "retf") and dirty:
            bad.append((addr, text))
    return bad


def map_code(map_path):
    """CODE ranges, code symbols and member contributions from a verbose OpenWatcom map."""
    ranges, syms, contributions = [], [], []
    owners, module, verbose = {}, None, False
    seg = re.compile(r"^(\S(?:.*\S)?)\s+CODE\s+\S+\s+([0-9a-f]{8})\s+([0-9a-f]{8})\s*$")
    with open(map_path, encoding="latin-1") as f:
        lines = f.read().splitlines()
    for ln in lines:
        if "|   Module Segments   |" in ln:
            verbose, module = True, None
        if verbose:
            m = re.fullmatch(r"\s*([0-9a-f]{8})\s+!\s+([0-9a-f]{8})\s*", ln[53:])
            if not m and re.fullmatch(r"\S+\.obj", ln.strip()) and not ln[0].isspace():
                module = ln.strip()      # a long name, on a line of its own before its rows
            if m:
                module = ln[:16].strip() or module
                start, size = (int(v, 16) for v in m.groups())
                if size and ln[38:53].strip() == "CODE":
                    candidates = owners.get(module, ())
                    archive = next(iter(candidates)) if len(candidates) == 1 else None
                    contributions.append((start, start + size, archive, module, ln[16:38].strip()))
            continue
        m = seg.fullmatch(ln)
        if m:
            a, n = int(m.group(2), 16), int(m.group(3), 16)
            if n:
                ranges.append((a, a + n))
            continue
        m = re.fullmatch(r"Module: (.+)\(([^()]+)\)", ln)
        if m:
            file, module = m.groups()
            archive = file.replace("\\", "/").rsplit("/", 1)[-1]
            owners.setdefault(module, set()).add(archive)
            continue
        m = re.match(r"([0-9a-f]{8})[*+ ]\s+(\S+)\s*$", ln)
        if m and module:
            syms.append((int(m.group(1), 16), m.group(2), module))
    if not ranges or not contributions:
        raise ValueError("a verbose OpenWatcom map with CODE segments is required")
    return sorted(ranges), sorted(s for s in syms if _in(ranges, s[0])), contributions


def ambiguity_site(addr, mnemonic, raw, contributions):
    matches = [(archive, module, segment, addr - start, mnemonic, raw.hex())
               for start, end, archive, module, segment in contributions
               if start <= addr and addr + len(raw) <= end]
    return matches[0] if len(matches) == 1 else None


def symbol_at(syms, a):
    lo, hi = 0, len(syms)
    while lo < hi:
        mid = (lo + hi) // 2
        if syms[mid][0] <= a:
            lo = mid + 1
        else:
            hi = mid
    if lo == 0:
        return "?"
    s = syms[lo - 1]
    return f"{s[1]}+{a - s[0]:#x} ({s[2]})"
