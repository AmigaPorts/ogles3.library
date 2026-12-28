/*
 * convgroup: a static buffer's interleaved arrays into the GPU's byte order,
 * ways to do them (docs/GLES3_PLAN.md, the port's report on 1.9: their
 * buffers of 42,774 vertices of 32 bytes and 85,857 of 36 took 50 and 63 ns
 * a vertex, a pass over the buffer for each array). Needs no GL.
 *   usage: convgroup
 * Lines: GROUP <layout> <vertices>: ns a vertex: a pass an array; in strips
 * of 16, 32, 64, 128 KB of the source, each array's part in turn; one pass into
 * separate copies; one pass, the layout kept.
 */
#include <stdio.h>
#include <string.h>
#include <exec/types.h>
#include <exec/memory.h>
#include <devices/timer.h>
#include <proto/exec.h>
#include <proto/timer.h>
#include <GLES3/gl3.h>
#include "../../ogles3/convert.c"

struct Device *TimerBase;
static struct timerequest tr;
static ULONG efreq;

static double now_us(void)
{
    struct EClockVal e;
    ReadEClock(&e);
    return ((double)e.ev_hi * 4294967296.0 + (double)e.ev_lo) * 1e6 / (double)efreq;
}

struct arr { int off, n; GLenum type; };
static const struct { const char *name; ULONG stride; int na; struct arr a[4]; } lay[] = {
    {"3f 3f 2f", 32, 3, {{0, 3, GL_FLOAT}, {12, 3, GL_FLOAT}, {24, 2, GL_FLOAT}}},
    {"3f 3f 2f 4ub", 36, 4, {{0, 3, GL_FLOAT}, {12, 3, GL_FLOAT}, {24, 2, GL_FLOAT}, {32, 4, GL_UNSIGNED_BYTE}}}};

static void passes(int l, UBYTE **d, const UBYTE *s, ULONG count, ULONG strip)
{
    ULONG st = lay[l].stride, at, n;
    int k;
    for (at = 0; at < count; at += n) {
        n = count - at < strip ? count - at : strip;
        for (k = 0; k < lay[l].na; k++) {
            ULONG out = (ULONG)lay[l].a[k].n * (lay[l].a[k].type == GL_FLOAT ? 4 : 1);
            ogles2_convert_elems(d[k] + at * out, out, s + at * st + lay[l].a[k].off, st, n, lay[l].a[k].n,
                                 lay[l].a[k].type);
        }
    }
}

#define S3A SWAP_LONG("d0") SWAP_LONG("d1") SWAP_LONG("d2")
#define S3B SWAP_LONG("d3") SWAP_LONG("d4") SWAP_LONG("d5")
#define S2 SWAP_LONG("d6") SWAP_LONG("d7")
/* one pass, three copies (and the colours) */
static __attribute__((noinline)) void one_pass(int l, UBYTE **d, const UBYTE *s, ULONG count)
{
    register UBYTE *p = d[0], *q = d[1], *r = d[2], *c = d[3];
    const UBYTE *end = s + count * lay[l].stride;
    if (lay[l].na == 3)
        __asm__ volatile("1:\tmovem.l (%0)+,%%d0-%%d7\n\t" S3A S3B S2
                         "movem.l %%d0-%%d2,(%1)\n\tlea (12,%1),%1\n\tmovem.l %%d3-%%d5,(%2)\n\tlea (12,%2),%2\n\t"
                         "movem.l %%d6-%%d7,(%3)\n\taddq.l #8,%3\n\tcmp.l %4,%0\n\tjbne 1b"
                         : "+a"(s), "+a"(p), "+a"(q), "+a"(r) : "a"(end)
                         : "d0", "d1", "d2", "d3", "d4", "d5", "d6", "d7", "cc", "memory");
    else
        __asm__ volatile("1:\tmovem.l (%0)+,%%d0-%%d7\n\t" S3A S3B S2
                         "movem.l %%d0-%%d2,(%1)\n\tlea (12,%1),%1\n\tmovem.l %%d3-%%d5,(%2)\n\tlea (12,%2),%2\n\t"
                         "movem.l %%d6-%%d7,(%3)\n\taddq.l #8,%3\n\tmove.l (%0)+,(%5)+\n\tcmp.l %4,%0\n\tjbne 1b"
                         : "+a"(s), "+a"(p), "+a"(q), "+a"(r) : "a"(end), "a"(c)
                         : "d0", "d1", "d2", "d3", "d4", "d5", "d6", "d7", "cc", "memory");
}

/* one pass, the layout kept */
static __attribute__((noinline)) void kept(int l, UBYTE *d, const UBYTE *s, ULONG count)
{
    const UBYTE *end = s + count * lay[l].stride;
    if (lay[l].na == 3)
        ogles2_swap_longs((ULONG *)d, (const ULONG *)s, count * 8);
    else
        __asm__ volatile("1:\tmovem.l (%0)+,%%d0-%%d7\n\t" S3A S3B S2
                         "movem.l %%d0-%%d7,(%1)\n\tlea (32,%1),%1\n\tmove.l (%0)+,(%1)+\n\tcmp.l %2,%0\n\tjbne 1b"
                         : "+a"(s), "+a"(d) : "a"(end)
                         : "d0", "d1", "d2", "d3", "d4", "d5", "d6", "d7", "cc", "memory");
}

int main(void)
{
    static const ULONG cnt[] = {128, 1000, 4000, 16000, 42774, 85857};
    static const int rounds[] = {200, 60, 20, 10, 6, 6};
    const ULONG most = 85857UL * 36 + 64;
    UBYTE *src = AllocVec(most, MEMF_FAST), *ref[4], *d[4], *whole = AllocVec(most, MEMF_FAST);
    int l, k, c, r, w, rc = 20;
    ULONG i, x = 12345, bad = 0;
    for (k = 0; k < 4; k++) {
        d[k] = AllocVec(85857UL * 12 + 64, MEMF_FAST);
        ref[k] = AllocVec(85857UL * 12 + 64, MEMF_FAST);
        if (!d[k] || !ref[k])
            return 20;
    }
    if (!src || !whole || OpenDevice((STRPTR)TIMERNAME, UNIT_ECLOCK, (struct IORequest *)&tr, 0))
        return 20;
    TimerBase = tr.tr_node.io_Device;
    {
        struct EClockVal e;
        efreq = ReadEClock(&e);
    }
    for (i = 0; i < most / 4; i++)
        ((ULONG *)src)[i] = x = x * 1103515245UL + 12345UL;
    for (l = 0; l < 2; l++) {
        ULONG n = 5001;
        passes(l, ref, src, n, n);
        for (w = 0; w < 2; w++) {
            for (k = 0; k < 4; k++)
                memset(d[k], 0, n * 12);
            if (w)
                one_pass(l, d, src, n);
            else
                passes(l, d, src, n, 100);
            for (k = 0; k < lay[l].na; k++)
                if (memcmp(ref[k], d[k], n * (ULONG)lay[l].a[k].n * (lay[l].a[k].type == GL_FLOAT ? 4 : 1)))
                    bad++;
        }
        kept(l, whole, src, n);
        for (k = 0; k < lay[l].na; k++) {
            ULONG out = (ULONG)lay[l].a[k].n * (lay[l].a[k].type == GL_FLOAT ? 4 : 1);
            for (i = 0; i < n; i++)
                if (memcmp(ref[k] + i * out, whole + i * lay[l].stride + lay[l].a[k].off, out)) {
                    bad++;
                    break;
                }
        }
    }
    printf("%s: the ways agree\n", bad ? "FAIL" : "PASS");
    printf("ns a vertex: a pass an array | strips of 16, 32, 64, 128 KB | one pass | one, layout kept\n");
    for (l = 0; l < 2; l++)
        for (c = 0; c < 6; c++) {
            double t[7] = {1e9, 1e9, 1e9, 1e9, 1e9, 1e9, 1e9}, t0;
            for (r = 0; r < rounds[c]; r++)
                for (w = 0; w < 7; w++) {
                    t0 = now_us();
                    if (w == 0)
                        passes(l, d, src, cnt[c], cnt[c]);
                    else if (w < 5)
                        passes(l, d, src, cnt[c], (8192UL << w) / lay[l].stride);
                    else if (w == 5)
                        one_pass(l, d, src, cnt[c]);
                    else
                        kept(l, whole, src, cnt[c]);
                    t0 = now_us() - t0;
                    if (t0 < t[w])
                        t[w] = t0;
                }
            printf("GROUP %-13s %6lu:", lay[l].name, (unsigned long)cnt[c]);
            for (w = 0; w < 7; w++)
                printf(" %3ld.%ld", (long)(t[w] * 1000.0 / (double)cnt[c]), (long)(t[w] * 10000.0 / (double)cnt[c]) % 10);
            printf("\n");
        }
    rc = bad ? 20 : 0;
    printf("DONE\n");
    CloseDevice((struct IORequest *)&tr);
    FreeVec(src);
    FreeVec(whole);
    for (k = 0; k < 4; k++) {
        FreeVec(d[k]);
        FreeVec(ref[k]);
    }
    return rc;
}
