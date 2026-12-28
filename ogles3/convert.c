/*
 * Vertex arrays into the GPU's byte order (ogles2_convert_elems: draw.c's
 * client arrays and streams at each draw, buffer.c's copies of static
 * buffers) and 16-bit indices (ogles2_swap_halves: buffer.c's idx_convert).
 * tests/perf/convbench.c includes this file: it times them and compares every
 * result with the loops they replaced (2026-12-23). A file of their own also
 * because GCC counts an asm's lines as instructions: in draw.c these loops
 * used up its inlining, and glDrawElements became a stub (one more call a
 * draw; tools/perf/funcsizes.sh shows such changes).
 *
 * Emu68 runs a memory access as dearly as several register operations, and a
 * taken or tested branch too: an element is read and written whole (movem),
 * its bytes swapped in registers, and the loops are written out by hand:
 * GCC's own unrolling spent up to seven compares and branches a call on the
 * elements left over, and swapped 16-bit values in memory.
 *
 * What an element leaves of its last long word (dst_stride is a whole number
 * of them) gets whatever is there: the GPU does not read it. The last
 * element is read to its own end only: the memory after it may not be the
 * array's.
 */
#include "convert.h"

/* `count` elements, each moved from (%0) to (%1) by V, src_stride and
 * dst_stride apart; V's registers after it. dst, src and count are used up.
 * Eight a pass (a pass's end costs about 6 ns), then four, then the rest. */
#define CONV_NEXT "adda.l %3,%0\n\tadda.l %4,%1\n\t"
#define CONV_4(V) V CONV_NEXT V CONV_NEXT V CONV_NEXT V CONV_NEXT
#define CONV_LOOP(n, V, ...)                                                                            \
    __asm__ volatile("1:\n\t" V "subq.l #1,%2\n\tjbne 1b"                                               \
                     : "+a"(src), "+a"(dst), "+d"(n)                                                    \
                     : "r"(src_stride), "r"(dst_stride) : __VA_ARGS__, "cc", "memory")
#define CONV_ELEMENTS(V, ...)                                                                           \
    do {                                                                                                \
        ULONG eights = count >> 3;                                                                      \
        if (eights)                                                                                     \
            CONV_LOOP(eights, CONV_4(V) CONV_4(V), __VA_ARGS__);                                        \
        if (count & 4)                                                                                  \
            __asm__ volatile(CONV_4(V) : "+a"(src), "+a"(dst), "+d"(count)                              \
                             : "r"(src_stride), "r"(dst_stride) : __VA_ARGS__, "cc", "memory");         \
        count &= 3;                                                                                     \
        if (count)                                                                                      \
            CONV_LOOP(count, V CONV_NEXT, __VA_ARGS__);                                                 \
    } while (0)

/* n long words from s to d, each four registers' worth swapped by S: 32 a
 * pass, then four; n & 3 are left */
#define CONV_4LONGS(S, to) "movem.l (%0)+,%%d0-%%d3\n\t" S "movem.l %%d0-%%d3,(" to "%1)\n\t"
#define CONV_LONGS(S)                                                                                   \
    do {                                                                                                \
        ULONG q = n >> 5;                                                                               \
        if (q)                                                                                          \
            __asm__ volatile("1:\n\t" CONV_4LONGS(S, "") CONV_4LONGS(S, "16,") CONV_4LONGS(S, "32,")     \
                             CONV_4LONGS(S, "48,") CONV_4LONGS(S, "64,") CONV_4LONGS(S, "80,")          \
                             CONV_4LONGS(S, "96,") CONV_4LONGS(S, "112,")                               \
                             "lea (128,%1),%1\n\tsubq.l #1,%2\n\tjbne 1b"                               \
                             : "+a"(s), "+a"(d), "+d"(q) : : "d0", "d1", "d2", "d3", "cc", "memory");   \
        q = n >> 2 & 7;                                                                                 \
        if (q)                                                                                          \
            __asm__ volatile("1:\n\t" CONV_4LONGS(S, "") "lea (16,%1),%1\n\tsubq.l #1,%2\n\tjbne 1b"    \
                             : "+a"(s), "+a"(d), "+d"(q) : : "d0", "d1", "d2", "d3", "cc", "memory");   \
        n &= 3;                                                                                         \
    } while (0)

/* n long words in the other byte order */
static inline void swap_longs(ULONG *d, const ULONG *s, ULONG n)
{
    CONV_LONGS(SWAP4);
    if (n)
        __asm__ volatile("1:\n\tmove.l (%0)+,%%d0\n\t" SWAP_LONG("d0") "move.l %%d0,(%1)+\n\tsubq.l #1,%2\n\tjbne 1b"
                         : "+a"(s), "+a"(d), "+d"(n) : : "d0", "cc", "memory");
}

/* n long words as they are (memcpy: 160 ns a call more) */
static inline void copy_longs(ULONG *d, const ULONG *s, ULONG n)
{
    CONV_LONGS("");
    if (n)
        __asm__ volatile("1:\n\tmove.l (%0)+,(%1)+\n\tsubq.l #1,%2\n\tjbne 1b"
                         : "+a"(s), "+a"(d), "+d"(n) : : "cc", "memory");
}

/* n long words of two 16-bit values each */
void ogles2_swap_halves(ULONG *d, const ULONG *s, ULONG n)
{
    CONV_LONGS(SWAP_HALVES("d0") SWAP_HALVES("d1") SWAP_HALVES("d2") SWAP_HALVES("d3"));
    if (n)
        __asm__ volatile("1:\n\tmove.l (%0)+,%%d0\n\t" SWAP_HALVES("d0") "move.l %%d0,(%1)+\n\tsubq.l #1,%2\n\tjbne 1b"
                         : "+a"(s), "+a"(d), "+d"(n) : : "d0", "cc", "memory");
}

/* An IEEE half float (the 68k's order) as a float's bits */
static inline ULONG half_bits(ULONG h)
{
    ULONG s = (h & 0x8000UL) << 16, m = h & 0x7FFFUL, e = 113UL << 23;
    if (m - 0x400UL < 0x7800UL) /* neither zero nor denormal, infinite or NaN */
        return s | ((m << 13) + 0x38000000UL);
    if (!m)
        return s;
    if (m >= 0x7C00UL)
        return s | 0x7F800000UL | (m & 0x3FFUL) << 13;
    while (!(m & 0x400UL)) { /* denormal: m / 2^24 */
        m <<= 1;
        e -= 1UL << 23;
    }
    return s | e | (m & 0x3FFUL) << 13;
}

/* The conversions to 32-bit floats (ES 3.0 2.1.6's): functions of their own,
 * so the copies GLES2's types need keep their registers (with them inline
 * GCC saved the FPU's on every call; tests/perf/drawbench). */
static __attribute__((noinline)) void convert_half3(UBYTE *dst, ULONG dst_stride, const UBYTE *src, ULONG src_stride,
                                                    ULONG count)
{
    for (; count; count--, src += src_stride, dst += dst_stride) {
        ULONG xy = *(const ULONG *)src, x, y, z;
        x = half_bits(xy >> 16);
        y = half_bits(xy & 0xFFFFUL);
        z = half_bits(*(const UWORD *)(src + 4));
        __asm__ volatile("ror.w #8,%0\n\tswap %0\n\tror.w #8,%0\n\t"
                         "ror.w #8,%1\n\tswap %1\n\tror.w #8,%1\n\t"
                         "ror.w #8,%2\n\tswap %2\n\tror.w #8,%2\n\t"
                         "move.l %0,(%3)\n\tmove.l %1,4(%3)\n\tmove.l %2,8(%3)"
                         : "+d"(x), "+d"(y), "+d"(z) : "a"(dst) : "memory");
    }
}

/* f's bits in the GPU's byte order */
static inline ULONG gpu_float(GLfloat f)
{
    ULONG u;
    __asm__("fmove.s %1,%0\n\tror.w #8,%0\n\tswap %0\n\tror.w #8,%0" : "=d"(u) : "f"(f) : "cc");
    return u;
}

/* One loop for each of the types: E makes the float of the long word w */
#define INT_FLOATS(E)                                                                                   \
    for (; count; count--, src += src_stride, dst += dst_stride)                                        \
        for (k = 0; k < n; k++) {                                                                       \
            ULONG w = ((const ULONG *)src)[k];                                                          \
            ((ULONG *)dst)[k] = gpu_float(E);                                                           \
        }
static __attribute__((noinline)) void convert_to_float(UBYTE *dst, ULONG dst_stride, const UBYTE *src,
                                                       ULONG src_stride, ULONG count, GLint n, GLenum type)
{
    GLint k;
    GLfloat f;
    switch (type - CONV_INT_FLOAT) {
    case 0:  INT_FLOATS((GLfloat)(LONG)w) break;
    case 1:  INT_FLOATS((f = (GLfloat)((double)(LONG)w / 2147483647.0), f < -1.0f ? -1.0f : f)) break;
    case 2:  INT_FLOATS((GLfloat)w) break;
    default: INT_FLOATS((GLfloat)((double)w / 4294967295.0)) break;
    }
}

void ogles2_convert_elems(UBYTE *dst, ULONG dst_stride, const UBYTE *src, ULONG src_stride, ULONG count, GLint n,
                          GLenum type)
{
    if (!count)
        return;
    if (type == GL_FLOAT)
        goto longs;
    switch (type) {
    case GL_INT: /* ES 3.0's 32-bit words: integers read as such, the packed 2_10_10_10 */
    case GL_UNSIGNED_INT:
    case GL_INT_2_10_10_10_REV:
    case GL_UNSIGNED_INT_2_10_10_10_REV:
    case GL_FIXED:
    longs:
        /* Word loads straight from the array (the 68020 reads any address;
         * -fno-strict-aliasing): the copy is most of a draw's CPU time. */
        if (src_stride == (ULONG)n * 4 && dst_stride == src_stride)
            swap_longs((ULONG *)dst, (const ULONG *)src, count * (ULONG)n);
        else if (n == 3) /* strided: a position in a 4-float slot, interleaved arrays */
            CONV_ELEMENTS("movem.l (%0),%%d0-%%d2\n\t" SWAP_LONG("d0") SWAP_LONG("d1") SWAP_LONG("d2")
                          "movem.l %%d0-%%d2,(%1)\n\t", "d0", "d1", "d2");
        else if (n == 2)
            CONV_ELEMENTS("movem.l (%0),%%d0-%%d1\n\t" SWAP_LONG("d0") SWAP_LONG("d1") "movem.l %%d0-%%d1,(%1)\n\t",
                          "d0", "d1");
        else if (n == 4)
            CONV_ELEMENTS("movem.l (%0),%%d0-%%d3\n\t" SWAP4 "movem.l %%d0-%%d3,(%1)\n\t", "d0", "d1", "d2", "d3");
        else
            CONV_ELEMENTS("move.l (%0),%%d0\n\t" SWAP_LONG("d0") "move.l %%d0,(%1)\n\t", "d0");
        return;
    case GL_SHORT:
    case GL_UNSIGNED_SHORT:
    case GL_HALF_FLOAT:
        if (src_stride == dst_stride && src_stride == (ULONG)n * 2) { /* packed: 2 or 4 */
            ogles2_swap_halves((ULONG *)dst, (const ULONG *)src, count * (ULONG)n / 2);
        } else if (n == 2) {
            CONV_ELEMENTS("move.l (%0),%%d0\n\t" SWAP_HALVES("d0") "move.l %%d0,(%1)\n\t", "d0");
        } else if (n == 1) {
            CONV_ELEMENTS("move.w (%0),%%d0\n\tror.w #8,%%d0\n\tmove.w %%d0,(%1)\n\t", "d0");
        } else {
            if (n == 3) /* with the two bytes after them: not the last element */
                count--;
            CONV_ELEMENTS("movem.l (%0),%%d0-%%d1\n\t" SWAP_HALVES("d0") SWAP_HALVES("d1") "movem.l %%d0-%%d1,(%1)\n\t",
                          "d0", "d1");
            if (n == 3)
                __asm__ volatile("move.l (%0),%%d0\n\tmove.w 4(%0),%%d1\n\t" SWAP_HALVES("d0") "ror.w #8,%%d1\n\t"
                                 "move.l %%d0,(%1)\n\tmove.w %%d1,4(%1)"
                                 : : "a"(src), "a"(dst) : "d0", "d1", "cc", "memory");
        }
        return;
    case CONV_HALF3_FLOAT:
        convert_half3(dst, dst_stride, src, src_stride, count);
        return;
    case CONV_INT_FLOAT:
    case CONV_INT_FLOAT + 1:
    case CONV_INT_FLOAT + 2:
    case CONV_INT_FLOAT + 3:
        convert_to_float(dst, dst_stride, src, src_stride, count, n, type);
        return;
    default: /* bytes: no swap */
        if (n == 4) {
            if (src_stride == 4 && dst_stride == 4) /* packed colours */
                copy_longs((ULONG *)dst, (const ULONG *)src, count);
            else /* colours: one word each */
                CONV_ELEMENTS("move.l (%0),(%1)\n\t", "d0");
        } else if (n == 3) { /* with the byte after them: not the last */
            count--;
            CONV_ELEMENTS("move.l (%0),(%1)\n\t", "d0");
            *(UWORD *)dst = *(const UWORD *)src;
            dst[2] = src[2];
        } else if (n == 2) {
            CONV_ELEMENTS("move.w (%0),(%1)\n\t", "d0");
        } else {
            CONV_ELEMENTS("move.b (%0),(%1)\n\t", "d0");
        }
        return;
    }
}

/* buffer.c's words (uniform and storage blocks, 32-bit indices) */
void ogles2_swap_longs(ULONG *d, const ULONG *s, ULONG n)
{
    swap_longs(d, s, n);
}
