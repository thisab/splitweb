/* Run-time CPU detection for the dispatched MMX decoder routines (D4).
 *
 * Only the MMX configuration (SW_JPEG_MMX) built by OpenWatcom for 32-bit x86 has a body:
 * 1. CPUID is executed only if the ID flag (EFLAGS bit 21) can be toggled; a 386 or an
 *    early 486 without CPUID cannot toggle it, and the answer is "no MMX".
 * 2. CPUID leaf 0 must report a highest standard leaf of at least 1.
 * 3. MMX is present when CPUID leaf 1 reports EDX bit 23.
 * The original EFLAGS value is restored. The ".586" directive lets the inline assembler
 * accept CPUID inside these two sequences only; the rest of the module is 486 code. Nothing is cached (the library keeps no static
 * mutable state): a call costs a few hundred cycles, once per JPEG decode. This is the only
 * module where CPUID may appear (client-win32/tests/check_exe.py). It is kept apart from the
 * dispatcher so that no optimization can inline the detection into other code. */
#include "sw_internal.h"

#if defined(SW_JPEG_MMX) && defined(__WATCOMC__) && defined(__386__)

/* 1 if the ID flag can be changed (CPUID exists), else 0. */
static unsigned id_toggles(void);
#pragma aux id_toggles = \
    "pushfd" \
    "pop eax" \
    "mov ecx, eax" \
    "xor eax, 200000h" \
    "push eax" \
    "popfd" \
    "pushfd" \
    "pop eax" \
    "push ecx" \
    "popfd" \
    "xor eax, ecx" \
    "shr eax, 21" \
    "and eax, 1" \
    __value [__eax] \
    __modify __exact [__eax __ecx];

/* The highest standard CPUID leaf (leaf 0, EAX). */
static unsigned max_leaf(void);
#pragma aux max_leaf = \
    ".586" \
    "xor eax, eax" \
    "cpuid" \
    __value [__eax] \
    __modify __exact [__eax __ebx __ecx __edx];

/* The standard feature flags (leaf 1, EDX). */
static unsigned leaf1_edx(void);
#pragma aux leaf1_edx = \
    ".586" \
    "mov eax, 1" \
    "cpuid" \
    __value [__edx] \
    __modify __exact [__eax __ebx __ecx __edx];

int sw_cpu_mmx(void)
{
    if (!id_toggles())
        return 0;
    if (max_leaf() < 1)
        return 0;
    return (int)((leaf1_edx() >> 23) & 1U);
}

#else

int sw_cpu_mmx(void)
{
    return 0;
}

#endif
